import os,re,json,urllib.request,base64
env={}
p=r'E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\deploy\emqx\.env'
for line in open(p,encoding='utf-8',errors='replace'):
    line=line.strip()
    if not line or line.startswith('#') or '=' not in line: continue
    k,v=line.split('=',1); env[k.strip()]=v.strip().strip('"')
host=env.get('EMQX_HTTP_HOST','127.0.0.1'); port=env.get('EMQX_HTTP_PORT','18083')
base='http://%s:%s/api/v5'%(host,port)
def req(path,method='GET',body=None,token=None):
    data=json.dumps(body).encode() if body is not None else None
    r=urllib.request.Request(base+path,data=data,method=method)
    r.add_header('Content-Type','application/json')
    if token: r.add_header('Authorization','Bearer '+token)
    with urllib.request.urlopen(r,timeout=10) as resp:
        return json.loads(resp.read().decode() or '{}')
tok=req('/login','POST',{'username':env['EMQX_DASHBOARD_USER'],'password':env['EMQX_DASHBOARD_PASS']})['token']
print('LOGIN ok')
cl=req('/clients?limit=50',token=tok)
print('clients total',cl.get('meta',{}).get('count'))
for c in cl.get('data',[]):
    print(' -',c.get('clientid'),c.get('username'),'connected=',c.get('connected'),'connected_at=',c.get('connected_at'),'ip=',c.get('ip_address'))
try:
    rt=req('/topics/iot%2Fv1%2Fdevices%2Fgateway_stm32_001%2Fstatus',token=tok)
    payload=rt.get('payload','')
    if payload:
        print('RETAINED status:',base64.b64decode(payload).decode('utf-8','replace'))
    else:
        print('RETAINED status: empty')
except Exception as e:
    print('retained query err',e)