import importlib.util
from pathlib import Path
import struct
import unittest
p=Path(__file__).parent/'verify-stage1-dispatch.py'
spec=importlib.util.spec_from_file_location('verify',p);v=importlib.util.module_from_spec(spec);spec.loader.exec_module(v)
def fv(payload=b'ROOTDATA',size=None,short_size=0,length=512):
    data=bytearray(bytes([255])*length)
    struct.pack_into('<Q',data,32,length);data[40:44]=b'_FVH';struct.pack_into('<H',data,48,56)
    header=bytearray(32);header[:16]=v.EARLY_PAYLOAD.bytes_le;header[18]=2;header[19]=1
    header[20:23]=short_size.to_bytes(3,'little');struct.pack_into('<Q',header,24,32+len(payload) if size is None else size)
    data[56:88]=header;data[88:88+len(payload)]=payload
    return bytes(data)
class Large(unittest.TestCase):
    def test_standard_section_preserved(self):
        self.assertEqual(v.only_section(bytes([8,0,0,0x19])+b'DATA',0x19),b'DATA')
    def test_extended_section_body_offset(self):
        data=bytes([255,255,255,0x19])+struct.pack('<I',12)+b'DATA'
        self.assertEqual(v.only_section(data,0x19),b'DATA')
    def test_extended_section_truncation(self):
        with self.assertRaises(ValueError):list(v.sections(bytes([255,255,255,0x19,8,0])))
    def test_extended_section_length_bounds(self):
        for length in (0,7,1000):
            with self.assertRaises(ValueError):list(v.sections(bytes([255,255,255,0x19])+struct.pack('<I',length)))
    def test_extended_ffs_body_offset(self):
        self.assertEqual(v.files(fv())[v.EARLY_PAYLOAD],(2,b'ROOTDATA'))
    def test_extended_ffs_short_size_must_be_zero(self):
        with self.assertRaisesRegex(ValueError,'extended FFS'):v.files(fv(short_size=32))
    def test_extended_ffs_size_bounds(self):
        for size in (0,31,1000):
            with self.assertRaises(ValueError):v.files(fv(size=size))
if __name__=='__main__':unittest.main()
