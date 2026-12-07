import os,re,json,time,urllib.request
p=r'E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\deploy\emqx\.env'
env={}
for line in open(p,encoding='utf-8',errors='replace'):
    line=line.strip()
    if not line or line.startswith('#') or '=' not in line: continue
    k,v=line.split('=',1); env[k.strip()]=v.strip().strip('"')
base='http://%s:%s/api/v5'%(env.get('EMQX_HTTP_HOST','127.0.0.1'),env.get('EMQX_HTTP_PORT','18083'))
log=open(r'E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\firmware\esp8266\tests\hardware\gateway_online_watch.log','a',encoding='utf-8')
def req(path,method='GET',body=None,token=None):
    data=json.dumps(body).encode() if body is not None else None
    r=urllib.request.Request(base+path,data=data,method=method)
    r.add_header('Content-Type','application/json')
    if token: r.add_header('Authorization','Bearer '+token)
    with urllib.request.urlopen(r,timeout=8) as resp: return json.loads(resp.read().decode() or '{}')
end=time.time()+1800
last=None
while time.time()<end:
    try:
        tok=req('/login','POST',{'username':env['EMQX_DASHBOARD_USER'],'password':env['EMQX_DASHBOARD_PASS']})['token']
        cl=req('/clients?limit=20',token=tok)
        ids=[c.get('clientid') for c in cl.get('data',[])]
        snap=json.dumps(ids)
        if snap!=last:
            log.write('%s clients=%s\n'%(time.strftime('%H:%M:%S'),snap)); log.flush(); last=snap
    except Exception as e:
        log.write('%s err=%s\n'%(time.strftime('%H:%M:%S'),e)); log.flush()
    time.sleep(10)
log.write('%s watcher end\n'%time.strftime('%H:%M:%S')); log.close()