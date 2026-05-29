KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

obj-m += mn88436.o
obj-m += dvb-usb-a681.o

# Force the mn88436.h consumer path to declare the real extern mndmd_attach()
# (the header otherwise stubs it out unless CONFIG_DVB_MN88436* is set), and
# make local headers resolvable for both objects.
ccflags-y += -DCONFIG_DVB_MN88436_MODULE -I$(src)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
