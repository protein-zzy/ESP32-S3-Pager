const $=id=>document.getElementById(id)
let token=sessionStorage.bb||'',state,current,timer,seq=0
const labels={open:'待办',done:'完成',cancelled:'取消',expired:'已过期'}
function error(e){
 $('alert').textContent=e.message
 $('alert').showPopover()
 clearTimeout(timer)
 timer=setTimeout(()=>$('alert').hidePopover(),5500)
}
async function api(url,method='GET',data){
 const r=await fetch(url,{method,headers:{Authorization:'Bearer '+token,'Content-Type':'application/json'},body:JSON.stringify(data)})
 const x=await r.json()
 if(!r.ok)throw Error(x.error||'请求失败')
 return x
}
function node(parent,type,text,fn){
 const el=document.createElement(type)
 el.textContent=text
 if(fn)el.onclick=()=>Promise.resolve(fn()).catch(error)
 parent.append(el)
 return el
}
async function refresh(){
 const n=++seq
 try{
  const s=await api('/admin/state')
  if(seq!==n)return
  state=s
  sessionStorage.bb=token
  $('login').hidden=true
  $('panel').hidden=false
  $('connection').textContent='已连接 · 版本 '+s.revision
  $('url').textContent='消息集 '+s.feed_id+'\n'+location.origin+'/v1/feed\n'+location.origin+'/v1/complete'
  render()
 }catch(e){$('connection').textContent='连接失败';error(e)}
}
const time=t=>new Date(t).toLocaleString('zh-CN',{hour12:false})
function render(){
 if(!state)return
 const root=$('list')
 root.replaceChildren()
 for(const x of state.items){
  const status=x.status==='open'&&Date.parse(x.expires_at)<=Date.now()?'expired':x.status
  if($('filter').value&&$('filter').value!==status)continue
  if(!(x.title+x.body).toLowerCase().includes($('search').value.trim().toLowerCase()))continue
  const a=node(root,'article','')
  const row=node(a,'div','');row.className='line'
  node(row,'h3',x.title)
  node(row,'em',(x.priority===2?'紧急 · ':'')+labels[status]).className=x.priority===2?'urgent':''
  if(x.body)node(a,'p',x.body)
  node(a,'p',time(x.due_at)+' — '+time(x.expires_at)+'　最近操作 · '+x.actor)
  const url='/admin/items/'+x.id
  if(status==='open')node(a,'button','完成',async()=>{await api(url,'PUT',{version:x.version,status:'done'});await refresh()}).className='primary'
  node(a,'button','编辑',()=>edit(x))
  node(a,'button','删除',async()=>{if(confirm('永久删除「'+x.title+'」？')){await api(url,'DELETE',{version:x.version});await refresh()}})
 }
 $('clients').replaceChildren()
 for(const c of state.clients){
  const a=node($('clients'),'article','')
  node(a,'h3',c.name+' · '+'ESP32')
  node(a,'p',c.seen?'上次访问 '+time(c.seen):'尚未连接')
  node(a,'button','撤销密钥',async()=>{if(confirm('撤销 '+c.name+' 的访问权限？')){await api('/admin/clients/'+c.id,'DELETE');await refresh()}})
 }
}
function local(t){
 const d=new Date(t)
 return new Date(+d-d.getTimezoneOffset()*60000).toISOString().slice(0,19)
}
function edit(x){
 current=x
 $('caption').textContent=x?'编辑事务':'新建事务'
 for(const k of ['title','body','priority','status'])$(k).value=x?.[k]??({priority:1,status:'open'}[k]||'')
 $('due_at').value=local(x?.due_at??Date.now())
 $('expires_at').value=local(x?.expires_at??Date.now()+86400000)
 $('editor').showModal()
}
function submit(id,fn){
 $(id).onsubmit=async e=>{
  e.preventDefault()
  const btn=$(id).querySelector('.primary')
  btn.disabled=true
  try{await fn()}catch(e){error(e)}finally{btn.disabled=false}
 }
}
submit('login',async()=>{token=$('secret').value.trim();await refresh();$('secret').value=''})
submit('edit',async()=>{
 const data={version:current?.version,priority:+$('priority').value,status:$('status').value,title:$('title').value,body:$('body').value}
 for(const k of ['due_at','expires_at'])data[k]=new Date($(k).value).toISOString().slice(0,19)+'Z'
 await api('/admin/items'+(current?'/'+current.id:''),current?'PUT':'POST',data)
 $('editor').close()
 await refresh()
})
submit('pair',async()=>{
 const r=await api('/admin/clients','POST',{name:$('name').value,role:'esp'})
 $('token').value=r.token
 $('issued').hidden=false
 $('token').select()
 await refresh()
})
$('hide').onclick=()=>{$('token').value='';$('issued').hidden=true}
$('logout').onclick=()=>{sessionStorage.removeItem('bb');location.reload()}
$('search').oninput=$('filter').onchange=render
$('add').onclick=()=>edit()
$('close').onclick=()=>$('editor').close()
const tabs=document.querySelectorAll('[data-tab]')
for(const t of tabs)t.onclick=()=>{for(const b of tabs){$(b.dataset.tab).hidden=b!==t;b.classList.toggle('active',b===t)}}
tabs[0].click()
if(token)refresh()
setInterval(()=>{if(state&&!document.hidden)refresh()},10000)
