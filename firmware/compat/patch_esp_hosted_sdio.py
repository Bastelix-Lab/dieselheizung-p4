#!/usr/bin/env python3
"""Create a build-only, checked correction of the esp_hosted 2.12.11 SDIO host.

The C6 reports how many bytes it has offered so far as a 20-bit running
counter (modulo 0x100000). esp_hosted 2.12.11 masks the register to 20 bits
and treats 0xFFFFF as a disconnected bus. 0xFFFFF is also an ordinary counter
value. The host has then already cleared the interrupt and never fetches the
packet, the C6 waits for exactly that and sends nothing more: Wi-Fi and
Bluetooth stay dead until the C6 is reset.

Upstream fixed the detection in 2.12.12 by comparing all 32 register bits. Only
that comparison is adopted here, so host and C6 firmware both stay at 2.12.11.
Upstream remains unchanged in managed_components; the generated source retains
its licence notices. Unknown upstream sources are rejected.
"""
import hashlib
from pathlib import Path
import sys

UPSTREAM_SHA256 = 'f8454328f5b9f0bee678fef95070466404d942bf4fc579e27a01546be8421221'

GUARD = '''	if (len == ESP_SLAVE_LEN_MASK) {
		ESP_LOGW(TAG, "PKT_LEN reg all-ones (bus read error); dropping read");
		return ESP_FAIL;
	}
'''
COMMENT_START = '	/* A cumulative-length register read of all-ones (== ESP_SLAVE_LEN_MASK) is\n'
CHECK = '''	/* Only all 32 bits set is the signature of a disconnected bus. 0xFFFFF in
	 * the lower 20 bits alone is a valid counter value and must be read. */
	if (%s == UINT32_MAX) {
		ESP_LOGE(TAG, "PKT_LEN reg 0xFFFFFFFF: SDIO bus fault; dropping read");
		return ESP_FAIL;
	}

	len &= ESP_SLAVE_LEN_MASK;
	if (len == ESP_SLAVE_LEN_MASK)
		ESP_LOGW(TAG, "PKT_LEN counter at 0xFFFFF (reg 0x%%08"PRIx32"): valid, reading on", %s);
'''


def adapt(data):
    if hashlib.sha256(data).hexdigest() != UPSTREAM_SHA256:
        raise ValueError('Unbekannter esp_hosted-Stand: SDIO-Korrektur neu prüfen '
                         '(ab 2.12.12 ist sie im Original enthalten).')
    text = data.decode()
    anchor = '	len &= ESP_SLAVE_LEN_MASK;\n\n' + COMMENT_START
    if text.count(anchor) != 2 or text.count(GUARD) != 2:
        raise ValueError('SDIO-Patchanker nicht eindeutig.')
    # First function gets the register value as argument, the second reads it into len.
    for raw in ('reg_val', 'raw_len'):
        start = text.index(anchor)
        end = text.index(GUARD, start) + len(GUARD)
        new = CHECK % (raw, raw)
        if raw == 'raw_len':
            new = '	const uint32_t raw_len = len;\n\n' + new
        text = text[:start] + new + text[end:]
    first = text.index('#include')
    text = (text[:first] + '// Adapted by Bastelix-Lab, 2026-12-20: valid PKT_LEN counter 0xFFFFF is no bus error.\n'
            + text[first:])
    return text.encode()


if __name__ == '__main__':
    try:
        if len(sys.argv) != 3:
            raise ValueError('Aufruf: source.c output.c')
        src, dst = map(Path, sys.argv[1:])
        result = adapt(src.read_bytes())
        dst.parent.mkdir(parents=True, exist_ok=True)
        if not dst.exists() or dst.read_bytes() != result:
            dst.write_bytes(result)
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
