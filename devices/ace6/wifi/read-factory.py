#!/usr/bin/env python3
"""Collect PLQ110 Wi-Fi firmware and permanent station address from stock Android."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile


def collect(adb, serial, output):
    command = [str(adb), '-s', serial]

    def shell(*arguments):
        return subprocess.check_output([*command, 'exec-out', *arguments])

    if shell('getprop', 'ro.product.model').strip() != b'PLQ110':
        raise ValueError('The selected device is not PLQ110')
    endpoint = '/sys/bus/pci/devices/0000:01:00.0'
    for name, expected in (('vendor', b'0x17cb'), ('device', b'0x1107')):
        if shell('su', '-c', f'cat {endpoint}/{name}').strip() != expected:
            raise ValueError(f'Unexpected WLAN PCI {name}')
    rfid = shell('su', '-c', 'cat /proc/oplusVersion/RFType').decode().strip()
    if not rfid.isdecimal():
        raise ValueError('Cannot read PLQ110 RFType')
    bdf = 'bdwlang.elf' if rfid == '5' else 'bdwlan.elf'
    factory = shell('su', '-c', 'ethtool -P wlan0').decode().strip()
    match = re.fullmatch(r'Permanent address: ((?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2})', factory)
    address = bytes.fromhex(match[1].replace(':', '')) if match else b''
    if not address or not any(address) or address[0] & 1:
        raise ValueError('Cannot read a valid factory Wi-Fi address')

    output.parent.mkdir(parents=True, exist_ok=True)
    if output.exists():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        stage = Path(scratch) / 'firmware'
        stage.mkdir()
        files = {}
        for name in ('amss20.bin', 'phy_ucode20.elf', 'qdss_trace_config_v2.cfg', 'regdb.bin', bdf):
            directory = '/odm/etc/wifi/kiwi' if name in (bdf, 'regdb.bin') else '/vendor/firmware_mnt/image/kiwi'
            source = f'{directory}/{name}'
            data = shell('su', '-c', f'cat {source}')
            expected = shell('su', '-c', f'sha256sum {source}').decode().split()[0]
            if not data or hashlib.sha256(data).hexdigest() != expected:
                raise ValueError(f'Firmware readback failed for {name}')
            (stage / name).write_bytes(data)
            files[name] = dict(source=source, size=len(data), sha256=expected)
        (stage / 'mac').write_text(address.hex(':') + '\n')
        (stage / 'mac').chmod(0o600)
        (stage / 'provenance.json').write_text(json.dumps(dict(model='PLQ110', pci_id='17cb:1107',
            rfid=int(rfid), bdf=bdf, files=files), indent=2) + '\n')
        stage.rename(output)
    print(f'PLQ110 RFType {rfid}: verified {bdf} and four firmware files')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--adb', type=Path, default=Path('adb'))
    parser.add_argument('--serial', required=True)
    args = parser.parse_args()
    collect(args.adb, args.serial, args.output)
