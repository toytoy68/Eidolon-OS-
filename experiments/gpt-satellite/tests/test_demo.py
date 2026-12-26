"""Actual loopback TCP -> Python receive -> native C RGB565 -> PPM."""
import socket
import subprocess
import sys
import threading
import unittest
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'relay'))
from relay import serve_connection

class DemoTest(unittest.TestCase):
    def test_tcp_render(self):
        with socket.socket() as listener:
            listener.bind(('127.0.0.1',0))
            listener.listen(2)
            listener.settimeout(8)
            port=listener.getsockname()[1]
            def run():
                try:
                    for _ in range(2):
                        conn,_=listener.accept()
                        with conn:
                            serve_connection(conn)
                except OSError:
                    pass
            worker=threading.Thread(target=run,daemon=True)
            worker.start()
            base=[sys.executable,str(ROOT/'relay'/'demo.py'),'--port',str(port)]
            online=subprocess.check_output(base,timeout=8)
            offline=subprocess.check_output(base+['--offline'],timeout=8)
            worker.join(8)
            self.assertFalse(worker.is_alive())
            header=b'P6\n800 480\n255\n'
            for data in (online,offline):
                self.assertTrue(data.startswith(header))
                self.assertEqual(len(data),len(header)+800*480*3)
            self.assertNotEqual(online,offline)
