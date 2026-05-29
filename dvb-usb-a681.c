// SPDX-License-Identifier: GPL-2.0
/*
 * Standalone dvb-usb glue for the MyGica / Geniatech A681 (A681B) ATSC USB
 * tuner (USB 1f4d:a681). The stick uses a Cypress FX2 bridge in front of a
 * Panasonic MN88436 8VSB/QAM demodulator with a MaxLinear MXL603 tuner.
 *
 * The MN88436 driver (mn88436.c, mndmd_attach) drives the MXL603 internally
 * over the same i2c bus, so no separate tuner module is required here. This
 * module only provides the USB bridge plumbing (control messages, i2c-over-usb,
 * gpio tuner reset and streaming control), borrowed from the in-kernel cxusb
 * driver's Conexant/D680-style reference design that the A681 is based on.
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/usb.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/delay.h>

#define DVB_USB_LOG_PREFIX "a681"
#include "dvb-usb.h"

#include "mn88436.h"

DVB_DEFINE_MOD_OPT_ADAPTER_NR(adapter_nr);

/* usb control commands (same opcodes as the cxusb reference bridge) */
#define MAX_XFER_SIZE     80
#define CMD_I2C_WRITE     0x08
#define CMD_I2C_READ      0x09
#define CMD_GPIO_WRITE    0x0e
#define CMD_STREAMING_ON  0x36
#define CMD_STREAMING_OFF 0x37

#define A681_DEMOD_GPIO   0x07	/* gpio line wired to the demod/tuner reset */
#define A681_TUNER_ADDR   0x60	/* MXL603 i2c address (0xC0 >> 1) */

struct a681_state {
	u8 data[MAX_XFER_SIZE];
};

static int a681_ctrl_msg(struct dvb_usb_device *d,
			 u8 cmd, const u8 *wbuf, int wlen, u8 *rbuf, int rlen)
{
	struct a681_state *st = d->priv;
	int ret;

	if (1 + wlen > MAX_XFER_SIZE) {
		warn("i2c wr: len=%d is too big!\n", wlen);
		return -EOPNOTSUPP;
	}
	if (rlen > MAX_XFER_SIZE) {
		warn("i2c rd: len=%d is too big!\n", rlen);
		return -EOPNOTSUPP;
	}

	mutex_lock(&d->data_mutex);
	st->data[0] = cmd;
	memcpy(&st->data[1], wbuf, wlen);
	ret = dvb_usb_generic_rw(d, st->data, 1 + wlen, st->data, rlen, 0);
	if (!ret && rbuf && rlen)
		memcpy(rbuf, st->data, rlen);

	mutex_unlock(&d->data_mutex);
	return ret;
}

static int a681_gpio_tuner(struct dvb_usb_device *d, u8 addr, int onoff)
{
	u8 o[2] = { addr, onoff };
	u8 i;
	int rc;

	rc = a681_ctrl_msg(d, CMD_GPIO_WRITE, o, 2, &i, 1);
	if (rc < 0)
		return rc;
	if (i == 0x01)
		return 0;

	dev_info(&d->udev->dev, "gpio_write failed.\n");
	return -EIO;
}

/* I2C over USB - Conexant/D680 reference protocol used by the A681 bridge */
static int a681_i2c_xfer(struct i2c_adapter *adap, struct i2c_msg msg[], int num)
{
	struct dvb_usb_device *d = i2c_get_adapdata(adap);
	int ret;
	int i;

	if (mutex_lock_interruptible(&d->i2c_mutex) < 0)
		return -EAGAIN;

	for (i = 0; i < num; i++) {
		if (msg[i].flags & I2C_M_RD) {
			/* read only */
			u8 obuf[3], ibuf[MAX_XFER_SIZE];

			if (1 + msg[i].len > sizeof(ibuf)) {
				warn("i2c rd: len=%d is too big!\n", msg[i].len);
				ret = -EOPNOTSUPP;
				goto unlock;
			}
			obuf[0] = 0;
			obuf[1] = msg[i].len;
			obuf[2] = msg[i].addr;
			if (a681_ctrl_msg(d, CMD_I2C_READ, obuf, 3,
					  ibuf, 1 + msg[i].len) < 0) {
				warn("i2c read failed");
				break;
			}
			memcpy(msg[i].buf, &ibuf[1], msg[i].len);
		} else if (i + 1 < num && (msg[i + 1].flags & I2C_M_RD) &&
			   msg[i].addr == msg[i + 1].addr) {
			/* write to then read from same address */
			u8 obuf[MAX_XFER_SIZE], ibuf[MAX_XFER_SIZE];

			if (3 + msg[i].len > sizeof(obuf)) {
				warn("i2c wr: len=%d is too big!\n", msg[i].len);
				ret = -EOPNOTSUPP;
				goto unlock;
			}
			if (1 + msg[i + 1].len > sizeof(ibuf)) {
				warn("i2c rd: len=%d is too big!\n",
				     msg[i + 1].len);
				ret = -EOPNOTSUPP;
				goto unlock;
			}
			obuf[0] = msg[i].len;
			obuf[1] = msg[i + 1].len;
			obuf[2] = msg[i].addr;
			memcpy(&obuf[3], msg[i].buf, msg[i].len);

			if (a681_ctrl_msg(d, CMD_I2C_READ, obuf, 3 + msg[i].len,
					  ibuf, 1 + msg[i + 1].len) < 0)
				break;

			if (ibuf[0] != 0x08)
				dev_info(&d->udev->dev,
					 "i2c read may have failed\n");

			memcpy(msg[i + 1].buf, &ibuf[1], msg[i + 1].len);
			i++;
		} else {
			/* write only */
			u8 obuf[MAX_XFER_SIZE], ibuf;

			if (2 + msg[i].len > sizeof(obuf)) {
				warn("i2c wr: len=%d is too big!\n", msg[i].len);
				ret = -EOPNOTSUPP;
				goto unlock;
			}
			obuf[0] = msg[i].addr;
			obuf[1] = msg[i].len;
			memcpy(&obuf[2], msg[i].buf, msg[i].len);

			if (a681_ctrl_msg(d, CMD_I2C_WRITE, obuf,
					  2 + msg[i].len, &ibuf, 1) < 0)
				break;
			if (ibuf != 0x08)
				dev_info(&d->udev->dev,
					 "i2c write may have failed\n");
		}
	}

	if (i == num)
		ret = num;
	else
		ret = -EREMOTEIO;

unlock:
	mutex_unlock(&d->i2c_mutex);
	return ret;
}

static u32 a681_i2c_func(struct i2c_adapter *adapter)
{
	return I2C_FUNC_I2C;
}

static struct i2c_algorithm a681_i2c_algo = {
	.master_xfer   = a681_i2c_xfer,
	.functionality = a681_i2c_func,
};

static int a681_streaming_ctrl(struct dvb_usb_adapter *adap, int onoff)
{
	u8 buf[2] = { 0x03, 0x00 };

	if (onoff)
		a681_ctrl_msg(adap->dev, CMD_STREAMING_ON, buf, 2, NULL, 0);
	else
		a681_ctrl_msg(adap->dev, CMD_STREAMING_OFF, NULL, 0, NULL, 0);

	return 0;
}

static struct mndmd_config a681_mndmd_cfg = {
	.tuner_address = A681_TUNER_ADDR,
};

static int a681_frontend_attach(struct dvb_usb_adapter *adap)
{
	struct dvb_usb_device *d = adap->dev;

	/* select required USB configuration */
	if (usb_set_interface(d->udev, 0, 0) < 0)
		err("set interface failed");

	/* unblock all USB pipes */
	usb_clear_halt(d->udev,
		usb_sndbulkpipe(d->udev, d->props.generic_bulk_ctrl_endpoint));
	usb_clear_halt(d->udev,
		usb_rcvbulkpipe(d->udev, d->props.generic_bulk_ctrl_endpoint));
	usb_clear_halt(d->udev,
		usb_rcvbulkpipe(d->udev,
				d->props.adapter[0].fe[0].stream.endpoint));

	/* reset the tuner via gpio */
	if (a681_gpio_tuner(d, A681_DEMOD_GPIO, 0) < 0) {
		err("clear tuner gpio failed");
		return -EIO;
	}
	msleep(100);
	if (a681_gpio_tuner(d, A681_DEMOD_GPIO, 1) < 0) {
		err("set tuner gpio failed");
		return -EIO;
	}
	msleep(100);

	/* attach MN88436 demod (drives the MXL603 tuner internally) */
	adap->fe_adap[0].fe = dvb_attach(mndmd_attach, &a681_mndmd_cfg,
					 &d->i2c_adap);
	if (adap->fe_adap[0].fe == NULL)
		return -EIO;

	return 0;
}

static struct dvb_usb_device_properties a681_properties;

static int a681_probe(struct usb_interface *intf,
		      const struct usb_device_id *id)
{
	if (dvb_usb_device_init(intf, &a681_properties,
				THIS_MODULE, NULL, adapter_nr) == 0)
		return 0;

	return -EINVAL;
}

enum {
	MYGICA_A681,
};

static struct usb_device_id a681_table[] = {
	[MYGICA_A681] = { USB_DEVICE(USB_VID_GTEK, 0xa681) },
	{}
};
MODULE_DEVICE_TABLE(usb, a681_table);

static struct dvb_usb_device_properties a681_properties = {
	.caps = DVB_USB_IS_AN_I2C_ADAPTER,

	.usb_ctrl = CYPRESS_FX2,

	.size_of_priv = sizeof(struct a681_state),

	.num_adapters = 1,
	.adapter = {
		{
			.num_frontends = 1,
			.fe = { {
				.streaming_ctrl  = a681_streaming_ctrl,
				.frontend_attach = a681_frontend_attach,

				.stream = {
					.type = USB_BULK,
					.count = 5,
					.endpoint = 0x02,
					.u = {
						.bulk = {
							.buffersize = 8192,
						}
					}
				},
			} },
		},
	},

	.i2c_algo = &a681_i2c_algo,

	.generic_bulk_ctrl_endpoint = 0x01,

	.num_device_descs = 1,
	.devices = {
		{
			"MyGica A681 ATSC",
			{ NULL },
			{ &a681_table[MYGICA_A681], NULL },
		},
	}
};

static struct usb_driver a681_driver = {
	.name		= "dvb_usb_a681",
	.probe		= a681_probe,
	.disconnect	= dvb_usb_device_exit,
	.id_table	= a681_table,
};

module_usb_driver(a681_driver);

MODULE_DESCRIPTION("MyGica/Geniatech A681 ATSC USB (MN88436 + MXL603)");
MODULE_LICENSE("GPL");
