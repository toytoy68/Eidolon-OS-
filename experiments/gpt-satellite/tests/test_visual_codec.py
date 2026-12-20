"""Visual codec and capability tests, all offline."""
import pathlib
import random
import struct
import sys
import tempfile
import unittest
import zlib
from zoneinfo import ZoneInfo
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/"relay"))
import visual_codec as v
import pi_relay as p


class VisualTest(unittest.TestCase):
    def reconstruct(self, w, h, raw):
        frames=list(v.image_frames(w,h,raw))
        self.assertTrue(all(1<=len(f)<=48 for f in frames))
        kind,width,height,encoding,crc=struct.unpack("!BHHBI",frames[0])
        self.assertEqual((kind,width,height,crc),(5,w,h,zlib.crc32(raw)))
        self.assertEqual(frames[-1],b"\x07")
        out=bytearray()
        for f in frames[1:-1]:
            kind,offset=struct.unpack("!BI",f[:5])
            self.assertEqual((kind,offset),(6,len(out)//2))
            if encoding==1:
                out.extend(f[5:])
            else:
                self.assertEqual((len(f)-5)%3,0)
                for i in range(5,len(f),3):
                    self.assertGreater(f[i],0)
                    out.extend(f[i+1:i+3]*f[i])
        self.assertEqual(out,raw)
        return encoding,len(frames)

    def test_raw_maximum(self):
        rng=random.Random(42)
        raw=bytes(rng.randrange(256) for _ in range(2*v.MAX_PIXELS))
        e,n=self.reconstruct(v.MAX_W,v.MAX_H,raw)
        self.assertEqual(e,1)
        self.assertEqual(n,3658+2)

    def test_rle_maximum(self):
        e,n=self.reconstruct(v.MAX_W,v.MAX_H,b"\xf8\0"*v.MAX_PIXELS)
        self.assertEqual(e,2)
        self.assertLess(n,30)

    def test_lab_image(self):
        e,n=self.reconstruct(*v.lab_image())
        self.assertEqual((e,n),(2,33))
        self.assertEqual(self.reconstruct(*v.lab_detail())[0],1)

    def test_dimensions_and_charts(self):
        for w,h,raw in ((0,1,b""),(321,1,b"xx"),(1,241,b"xx"),(2,2,b"xx")):
            with self.assertRaises(ValueError):list(v.image_frames(w,h,raw))
        self.assertEqual(v.chart(1,2,8,2,[-100,0,200]),bytes.fromhex("040102030802ff9c000000c8"))
        for args in ((1,1,8,2,[-1,0]),(3,1,8,2,[0,1]),(2,3,23,1,[1,2]),(1,2,0,1,[801,0]),(1,3,0,1,[0,101]),(1,1,0,1,[1]*13)):
            with self.assertRaises(ValueError):v.chart(*args)

    def test_local_file_conversion(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("optional offline converter needs Pillow")
        with tempfile.TemporaryDirectory() as d:
            root=pathlib.Path(d)
            path=root/"local.png"
            Image.new("RGB",(640,400),(255,0,0)).save(path)
            w,h,raw=v.image_file(path)
            self.assertEqual((w,h),(320,200))
            self.assertEqual(raw,b"\xf8\0"*(w*h))
            self.reconstruct(w,h,raw)
            path=root/"local.jpg"
            Image.new("RGB",(4,3),(20,110,220)).save(path)
            w,h,raw=v.image_file(path)
            self.assertEqual((w,h,len(raw)),(4,3,24))
            self.reconstruct(w,h,raw)
            path=root/"unsafe.gif"
            Image.new("RGB",(1,1)).save(path)
            with self.assertRaises(ValueError):v.image_file(path)

    def test_capability_is_opt_in(self):
        for caps,chat,visual,ok in ((13,True,True,True),(13,True,False,False),(13,False,True,False),(9,True,True,False),(5,True,False,True),(1,False,False,True)):
            s=p.Session(ZoneInfo("UTC"),chat_enabled=chat,visual_enabled=visual)
            if ok:self.assertEqual(s.handle(p.HELLO,1,bytes([caps]))[-2:],bytes([caps,1]))
            else:
                with self.assertRaises(p.ProtocolError):s.handle(p.HELLO,1,bytes([caps]))

    def test_pull_visuals_no_unsolicited_and_legacy(self):
        for caps,prompt,expected in ((13,"image",5),(13,"courbe",4),(13,"histogramme",4),(5,"image",None),(5,"graphique",3)):
            s=p.Session(ZoneInfo("UTC"),chat_enabled=True,visual_enabled=True)
            s.handle(p.HELLO,1,bytes([caps]))
            s.handle(p.CHAT_BEGIN,2,b"");s.handle(p.CHAT_WRITE,3,prompt.encode());s.handle(p.CHAT_SEND,4,b"")
            tags=[]
            for seq in range(5,150):
                wire=s.handle(p.CHAT_POLL,seq,b"")
                self.assertEqual(wire[4],p.CHAT_CHUNK)
                self.assertLessEqual(len(wire),60)
                tag=wire[12];tags.append(tag)
                if tag==2:break
            else:self.fail("no DONE")
            if expected is not None:self.assertIn(expected,tags)
            else:self.assertFalse(any(t>=4 for t in tags))
            if expected==5:self.assertIn(7,tags)
            self.assertEqual(s.chat_stage,0)


if __name__=="__main__":
    unittest.main()
