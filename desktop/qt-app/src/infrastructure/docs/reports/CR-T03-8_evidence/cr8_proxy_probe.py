import socket, threading, time, sys
import paho.mqtt.client as mqtt
class Proxy(threading.Thread):
    def __init__(self):
        super().__init__(daemon=True)
        self.srv=socket.socket(); self.srv.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
        self.srv.bind(('127.0.0.1',19089)); self.srv.listen(8); self.srv.settimeout(0.3)
        self.stop=False
    def pump(self,a,b):
        try:
            while True:
                d=a.recv(4096)
                if not d: break
                b.sendall(d)
        except OSError: pass
        finally:
            for s in (a,b):
                try: s.close()
                except OSError: pass
    def run(self):
        while not self.stop:
            try: c,_=self.srv.accept()
            except socket.timeout: continue
            except OSError: break
            u=socket.create_connection(('127.0.0.1',1883),timeout=2)
            threading.Thread(target=self.pump,args=(c,u),daemon=True).start()
            threading.Thread(target=self.pump,args=(u,c),daemon=True).start()
p=Proxy(); p.start(); time.sleep(0.3)
n=[0]
c=mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,'proxy-probe')
c.on_connect=lambda cl,u,f,rc,props: print('CONNACK rc=',rc)
c.on_message=lambda cl,u,msg: n.__setitem__(0,n[0]+1)
try:
    c.connect('127.0.0.1',19089,10); c.loop_start(); c.subscribe('iot/v1/devices/+/telemetry',1); time.sleep(6); c.loop_stop(); c.disconnect()
except Exception as e: print('ERR',e)
print('messages:',n[0])