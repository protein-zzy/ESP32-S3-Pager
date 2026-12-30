import {DatabaseSync} from 'node:sqlite'
import {randomBytes,createHash} from 'node:crypto'
import {readFileSync,writeFileSync,mkdirSync,existsSync} from 'node:fs'
import {join} from 'node:path'
import {createServer} from 'node:http'
import {createServer as secureServer} from 'node:https'
import {networkInterfaces} from 'node:os'

const dir=process.env.BB_DATA||'data'
mkdirSync(dir,{recursive:true})
const key=()=>randomBytes(24).toString('hex')
const hash=s=>createHash('sha256').update(s).digest('hex')
const file=join(dir,'admin.key')
if(!existsSync(file)) writeFileSync(file,key(),{flag:'wx',mode:0o600})
const admin=readFileSync(file,'utf8').trim()
if(admin.length<32) throw Error('管理员密钥过短')
const db=new DatabaseSync(join(dir,'bb.sqlite'))
db.exec(`PRAGMA journal_mode=WAL;
CREATE TABLE IF NOT EXISTS meta(rev INTEGER,feed TEXT);
CREATE TABLE IF NOT EXISTS items(id TEXT PRIMARY KEY, version INTEGER,title TEXT,body TEXT,due_at TEXT,expires_at TEXT,priority INTEGER,status TEXT,actor TEXT);
CREATE TABLE IF NOT EXISTS clients(id TEXT PRIMARY KEY,name TEXT,role TEXT,digest TEXT UNIQUE,seen INTEGER);
CREATE TABLE IF NOT EXISTS ops(client TEXT,op TEXT,input TEXT,result TEXT,PRIMARY KEY(client,op));
`)
const one=(q,...a)=>db.prepare(q).get(...a), run=(q,...a)=>db.prepare(q).run(...a)
const meta=()=>one('SELECT * FROM meta')
if(!meta())run('INSERT INTO meta VALUES(1,?)','personal-'+key().slice(0,8))
const feed=meta().feed
const all=()=>db.prepare('SELECT * FROM items ORDER BY due_at,id').all()
function check(ok,msg='参数不正确',code=400){
 if(!ok)throw Object.assign(Error(msg),{code})
}
function modify(data,id,actor){
 const old=id&&one('SELECT * FROM items WHERE id=?',id)
 if(id){
  check(old,'事务已删除',410)
  check(old.version===data.version,'事务已更新，请刷新后复核',409)
 }
 const x={...old,...data}
 const str=(s,max)=>typeof s==='string'&&Buffer.byteLength(s)<=max&&!/[\x00-\x08\x0B-\x1F\x7F]/.test(s)
 check(str(x.title,48)&&x.title.trim()&&!x.title.includes('\n'),'标题须为 1–48 字节且不能换行')
 check(str(x.body,384),'正文最多 384 字节')
 check([1,2].includes(x.priority)&&['open','done','cancelled'].includes(x.status))
 for(const t of [x.due_at,x.expires_at])check(typeof t==='string'&&/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$/.test(t)&&Number.isFinite(Date.parse(t))&&new Date(t).toISOString().replace('.000','')===t,'请填写有效 UTC 时间')
 check(x.expires_at>x.due_at,'截止时间必须晚于提醒时间')
 const uid=id||key().slice(0,16)
 run('INSERT OR REPLACE INTO items VALUES(?,?,?,?,?,?,?,?,?)',uid,(old?.version||0)+1,x.title.trim(),x.body,x.due_at,x.expires_at,x.priority,x.status,actor)
 run('UPDATE meta SET rev=rev+1')
 return one('SELECT * FROM items WHERE id=?',uid)
}
function snapshot(){
 const now=new Date().toISOString().slice(0,19)+'Z'
 const items=all().filter(x=>x.expires_at>now).map(({actor,...x})=>x)
 // Expiration changes the representation even without a write.
 const body={schema:1,feed_id:feed,revision:meta().rev,items}
 check(items.length<=32&&Buffer.byteLength(JSON.stringify(body))<=32768,'设备快照超过 32 条或 32 KiB，请删除旧事务',422)
 return body
}
function route(method,path,b,token,tag){
 const c=token===admin?{role:'admin',name:'管理后台'}:one('SELECT * FROM clients WHERE digest=?',hash(token))
 check(c,'密钥无效或已撤销',401)
 if(c.id&&Date.now()-c.seen>10000)run('UPDATE clients SET seen=? WHERE id=?',Date.now(),c.id)
 const action=method+' '+path
 check(c.role==='esp'||c.role==='admin','权限不足',403)
 if(action==='GET /v1/feed'){
  const body=snapshot(),etag='"'+hash(JSON.stringify(body)).slice(0,24)+'"'
  return {etag,code:tag===etag?304:200,body}
 }
 if(action==='POST /v1/complete'){
  check(c.role==='esp','请使用设备密钥',403)
  const {id,op_id,expected_version:v}=b
  check(b.feed_id===feed&&typeof id==='string'&&typeof op_id==='string'&&/^[\w.-]{1,80}$/.test(op_id)&&Number.isSafeInteger(v))
  const input=JSON.stringify([id,v]),prev=one('SELECT * FROM ops WHERE client=? AND op=?',c.id,op_id)
  if(prev){check(prev.input===input,'操作号已被占用',409);return JSON.parse(prev.result)}
  let x=one('SELECT * FROM items WHERE id=?',id)
  check(x,'事务已删除',410)
  if(x.status!=='done'){
   check(x.status==='open'&&Date.parse(x.expires_at)>Date.now(),'已取消或过期',410)
   x=modify({version:v,status:'done'},id,c.name)
  }
  const result={status:'done',version:x.version,revision:meta().rev}
  run('INSERT INTO ops VALUES(?,?,?,?)',c.id,op_id,input,JSON.stringify(result))
  return result
 }
 check(c.role==='admin','权限不足',403)
 if(action==='GET /admin/state')return {feed_id:feed,revision:meta().rev,items:all(),clients:db.prepare('SELECT id,name,role,seen FROM clients').all()}
 if(action==='POST /admin/clients'){
  check(typeof b.name==='string'&&b.name.trim()&&b.name.length<=32&&b.role==='esp')
  const token=key()
  run('INSERT INTO clients VALUES(?,?,?,?,0)',key().slice(0,16),b.name.trim(),b.role,hash(token))
  return {token}
 }
 if(action==='POST /admin/items') return modify(b,null,c.name)
 const match=path.match(/^\/admin\/(clients|items)\/([a-f0-9]{16})$/)
 if(match){
  const [,type,id]=match
  if(type==='items'){
   if(method==='PUT')return modify(b,id,c.name)
   if(method==='DELETE'){
    check(Number.isSafeInteger(b.version)&&run('DELETE FROM items WHERE id=? AND version=?',id,b.version).changes,'数据已变化，请刷新',409)
    run('UPDATE meta SET rev=rev+1')
    return {ok:true}
   }
  }else if(method==='DELETE'){
   run('DELETE FROM clients WHERE id=?',id)
   return {ok:true}
  }
 }
 check(false,'接口不存在',404)
}

db.exec('CREATE TABLE IF NOT EXISTS clock(next INTEGER)')
function tick(){
 const t=one('SELECT next FROM clock')?.next
 if(t&&Date.now()>=t){
  run('UPDATE meta SET rev=rev+1')
  run('DELETE FROM clock')
 }
 if(!one('SELECT * FROM clock')){
  const next=all().map(x=>Date.parse(x.expires_at)).filter(t=>t>Date.now()).sort((a,b)=>a-b)[0]
  run('INSERT INTO clock VALUES(?)',next||null)
 }
}
const files={'/':['index.html','text/html'],'/app.js':['app.js','text/javascript'],'/style.css':['style.css','text/css']}
async function handle(req,res){
 res.setHeader('Cache-Control','no-store')
 res.setHeader('X-Content-Type-Options','nosniff')
 res.setHeader('Content-Security-Policy',"default-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
 const path=req.url.split('?')[0]
 try{
  if(req.method==='GET'&&Object.hasOwn(files,path)){
   const [file,type]=files[path]
   res.setHeader('Content-Type',type+'; charset=utf-8')
   return res.end(readFileSync(new URL('./public/'+file,import.meta.url)))
  }
  res.setHeader('Content-Type','application/json; charset=utf-8')
  const parts=[]
  let size=0
  for await(const p of req){size+=p.length;check(size<=131072,'内容过大',413);parts.push(p)}
  let b={}
  if(size){
   check(req.headers['content-type']?.split(';')[0]==='application/json','请使用 JSON',415)
   try{b=JSON.parse(Buffer.concat(parts))}catch{check(false,'JSON 格式错误')}
   check(b&&typeof b==='object'&&!Array.isArray(b))
  }
  const token=req.headers.authorization?.match(/^Bearer ([a-zA-Z0-9_-]+)$/)?.[1]
  check(token,'需要密钥',401)
  db.exec('BEGIN IMMEDIATE')
  let result
  try{
   tick()
   const rev=meta().rev
   result=route(req.method,path,b,token,req.headers['if-none-match'])
   if(meta().rev!==rev){snapshot();run('DELETE FROM clock');tick()}
   db.exec('COMMIT')
  }catch(e){db.exec('ROLLBACK');throw e}
  if(result.etag){
   res.setHeader('ETag',result.etag)
   res.statusCode=result.code
   if(result.code===304)return res.end()
   result=result.body
  }
  res.end(JSON.stringify(result))
 }catch(e){
  res.statusCode=Number.isInteger(e.code)?e.code:500
  if(res.statusCode===500)console.error(e.message)
  res.end(JSON.stringify({error:res.statusCode===500?'服务内部错误':e.message}))
 }
}
const {BB_CERT,BB_KEY,BB_HOST='127.0.0.1',BB_PORT='8787'}=process.env
const tls=BB_CERT||BB_KEY
const server=tls?secureServer({cert:readFileSync(BB_CERT),key:readFileSync(BB_KEY)},handle):createServer(handle)
server.listen(Number(BB_PORT),BB_HOST,()=>{
 const hosts=BB_HOST==='0.0.0.0'?['127.0.0.1',...Object.values(networkInterfaces()).flat().filter(n=>!n.internal&&n.family==='IPv4').map(n=>n.address)]:[BB_HOST]
 for(const h of hosts)console.log('BB '+(tls?'https':'http')+'://'+h+':'+server.address().port)
 console.log('管理员密钥文件 / Admin key file: '+file)
})
