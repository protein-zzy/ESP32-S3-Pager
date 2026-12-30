import assert from 'node:assert/strict'
import {spawn} from 'node:child_process'
import {once} from 'node:events'
import {mkdtempSync,readFileSync,rmSync} from 'node:fs'
import {tmpdir} from 'node:os'
import {join} from 'node:path'
const dir=mkdtempSync(join(tmpdir(),'bb-test-'))
let proc,url,admin
async function start(){
 proc=spawn(process.execPath,['server.mjs'],{env:{...process.env,BB_DATA:dir,BB_HOST:'127.0.0.1',BB_PORT:'0',BB_CERT:'',BB_KEY:''},stdio:['ignore','pipe','inherit']})
 const [line]=await once(proc.stdout,'data')
 url=line.toString().split(/\s+/)[1]
 admin=readFileSync(join(dir,'admin.key'),'utf8')
}
async function stop(){if(proc?.exitCode===null&&proc.signalCode===null){proc.kill();await once(proc,'exit')}}
async function req(key,path,method='GET',data,code=200){
 const r=await fetch(url+path,{method,headers:{Authorization:'Bearer '+key,'Content-Type':'application/json'},body:JSON.stringify(data)})
 const x=await r.json()
 assert.equal(r.status,code,path+' '+JSON.stringify(x))
 return x
}
try{
 await start()
 for(const p of ['/','/style.css','/app.js'])assert.equal((await fetch(url+p)).status,200)
 await req('bad','/admin/state','GET',undefined,401)
 const issue=(name,role='esp')=>req(admin,'/admin/clients','POST',{name,role}).then(x=>x.token)
 const a=await issue('A'),b=await issue('B')
 await req(a,'/admin/state','GET',undefined,403)
 await req(admin,'/admin/clients','POST',{name:'invalid',role:'admin'},400)
 const base={title:'早会',body:'样机|演示\n时间',status:'open',priority:1,due_at:'2026-01-01T01:00:00Z',expires_at:'2099-01-02T00:00:00Z'}
 const create=x=>req(admin,'/admin/items','POST',x)
 const x=await create(base),path='/admin/items/'+x.id
 const feed=()=>req(b,'/v1/feed')
 const {feed_id}=await feed()
 const headers={Authorization:'Bearer '+a}
 const etag=(await fetch(url+'/v1/feed',{headers})).headers.get('etag')
 assert.equal((await fetch(url+'/v1/feed',{headers:{...headers,'If-None-Match':etag}})).status,304)
 await req(admin,path,'PUT',{version:1,title:'出门'})
 const done=(k,v,code=200)=>req(k,'/v1/complete','POST',{feed_id,id:x.id,expected_version:v,op_id:'1'},code)
 await done(a,1,409)
 const [r1,r2]=await Promise.all([done(a,2),done(b,2)])
 assert.deepEqual(r1,r2)
 assert.deepEqual(await done(a,2),r1)
 await done(a,3,409)
 assert.equal((await feed()).items[0].status,'done')
 console.log('PASS HTTP, auth, ETag, conflict, concurrent ESP confirmation and retry')
 assert.equal((await feed()).items[0].body,base.body)
 await create({...base,title:'第二条'})
 await stop();await start()
 assert.deepEqual(await done(a,2),r1)
 const items=(await feed()).items
 await req(admin,path,'DELETE',{version:items[0].version})
 assert.equal((await feed()).items.length,1)
 const client=(await req(admin,'/admin/state')).clients.find(c=>c.name==='A')
 await req(admin,'/admin/clients/'+client.id,'DELETE')
 await req(a,'/v1/feed','GET',undefined,401)
 for(let i=0;i<31;i++)await create(base)
 await req(admin,'/admin/items','POST',base,422)
 assert.equal((await feed()).items.length,32)
 console.log('PASS restart persistence, deletion, revocation and capacity rollback')
}finally{
 await stop()
 rmSync(dir,{recursive:true,force:true})
}
