import sys

d = open(sys.argv[1], 'rb').read()
print('captured_bytes', len(d))
if len(d) < 188 * 2:
    print('VERDICT: little/no data captured (frontend may not have locked or no TS delivered)')
    sys.exit()

N = min(len(d), 188 * 1000)
best = 0
best_off = -1
for off in range(188):
    c = 0
    i = off
    while i < N:
        if d[i] == 0x47:
            c += 1
        i += 188
    if c > best:
        best = c
        best_off = off

total = N // 188
pct = 100.0 * best / total if total else 0.0
print('packets_examined', total)
print('best_sync_hits', best, 'at_offset', best_off)
print('sync_alignment_pct', round(pct, 1))
print('first_48_bytes', d[:48].hex())

# byte-value distribution sanity (all-zeros vs noise vs real)
zeros = d[:N].count(0)
print('zero_byte_pct', round(100.0 * zeros / N, 1))

if pct > 90:
    print('VERDICT: VALID TS — clean 188-byte sync. Demod IS recovering data; issue is downstream (PSI/PID/filtering).')
elif pct > 15:
    print('VERDICT: PARTIAL sync — some structure but corrupted (marginal demod or intermittent TS).')
elif zeros > 95:
    print('VERDICT: ALL ZEROS — locked but no TS bytes delivered (TS output disabled / not flowing).')
else:
    print('VERDICT: NOISE — no 188-byte sync. Demod locks carrier but is NOT recovering valid data (inversion / IF / demod-config).')
