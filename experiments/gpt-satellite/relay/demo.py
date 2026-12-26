#!/usr/bin/env python3
"""Host adapter: receive a synthetic snapshot, render via native C to PPM stdout."""
import argparse
from pathlib import Path
import socket
import subprocess
import sys
from protocol import LabClient, receive, send, ProtocolError

def demo(port, width, height, offline, page, room):
    client = LabClient(voice=True)
    with socket.create_connection(("127.0.0.1",port),timeout=5) as conn:
        for msg in (client.hello(),):
            send(conn,msg);client.accept(receive(conn))
        send(conn,client.request("snapshot.get"));client.accept(receive(conn))
        if not offline:
            return render(client,width,height,page,room)
    client.disconnect()
    return render(client,width,height,page,room)

def render(client,width,height,page,room):
    view = client.view()
    values = view["snapshot"] or dict(solar_w=0,house_w=0,battery_pct=0,alerts=0)
    binary = Path(__file__).resolve().parents[1]/"build/panel-preview"
    args = [width,height,page,int(view["connected"]),int(view["snapshot"] is not None),
            values["solar_w"],values["house_w"],values["battery_pct"],values["alerts"],view["age_ms"],0,room]
    result = subprocess.run([str(binary),*map(str,args)],check=False)
    return result.returncode

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port",type=int,default=8765)
    p.add_argument("--resolution",choices=["800x480","1280x800"],default="800x480")
    p.add_argument("--offline",action="store_true")
    p.add_argument("--page",type=int,choices=range(6),default=4)
    p.add_argument("--room",choices=["salon","cuisine","chambre","bureau"],default="salon")
    a=p.parse_args()
    w,h=map(int,a.resolution.split("x"))
    try:
        return demo(a.port,w,h,a.offline,a.page,["salon","cuisine","chambre","bureau"].index(a.room))
    except (OSError,ProtocolError) as exc:
        print(f"demo error: {exc}",file=sys.stderr)
        return 1
if __name__ == "__main__":
    sys.exit(main())
