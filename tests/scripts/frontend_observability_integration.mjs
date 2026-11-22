// Task-owned loopback MySQL/Redis/ClickHouse integration. Run through the Windows Job Object supervisor.
import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import { createRequire } from 'node:module'
import { mkdir, readFile, readdir, writeFile } from 'node:fs/promises'
import { appendFileSync, existsSync } from 'node:fs'
import { createHash, randomUUID } from 'node:crypto'
import net from 'node:net'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

import { createDockerTestResources } from '../../../llysc/server_data/dev_tools/docker_test_resources.mjs'

assert.equal(process.platform, 'win32')
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'../..'), project=path.basename(root)==='qadmin'?'qadmin':'xbyb'
const qadmin=project==='qadmin', prefix=qadmin?'qadmin:':'xb:', pkg=qadmin?'observability':'frontendperf'
const argument=name=>{const index=process.argv.indexOf(name);return index>=0?process.argv[index+1]:undefined}
const selectedRuntimes=(argument('--runtimes')||(qadmin?'go,nest,rust':'go')).split(',')
const automaticRuntime=argument('--automatic')
assert.ok(selectedRuntimes.includes('go'),'Go is the shared contract reference for each matrix run')
const fixtureRecipes=argument('--runtime-config')?JSON.parse(await readFile(path.resolve(root,argument('--runtime-config')),'utf8')):{}
for(const name of selectedRuntimes)assert.ok(['go','nest','rust'].includes(name)||fixtureRecipes[name],'Missing fixture recipe for '+name)
const req=createRequire(path.join(root,'tests/package.json')), mysql=req('mysql2/promise'), Redis=req('ioredis')
const owner='frontend_fixture_'+Date.now()+'_'+randomUUID().slice(0,8), out=path.join(root,'.agent_tmp',new Date().toISOString().slice(0,10).replaceAll('-','')+'_frontend_db',owner)
const docker='C:/Program Files/Docker/Docker/resources/bin/docker.exe', go='C:/Program Files/Go/bin/go.exe'
await mkdir(out,{recursive:true})
const report={project,runtimes:selectedRuntimes,status:'running',checks:[],containers:[],children:[],sourceHashes:{},limitations:['Fixture identities replace login/JWT; real permission and platform tenant guards remain.','Only diagnostic tables and directly needed notification tables are initialized in task-owned databases.']}
const resources=await createDockerTestResources({owner,directory:out,containers:report.containers})
const hash=bytes=>createHash('sha256').update(bytes).digest('hex')
const say=message=>console.log('['+project+' frontend integration] '+message)
const save=()=>writeFile(path.join(out,'result.json'),JSON.stringify(report,null,2))
await writeFile(path.join(out,'README.md'),'# Frontend monitoring database integration\n\nDate: '+new Date().toISOString()+'\n\nPurpose: actual HTTP and project stores against task-owned MySQL/Redis/ClickHouse, no existing development or production changes.\n\nRun: Windows Node D:/code/ssx/llysc/server_data/dev_tools/browser/run.mjs --cwd '+root.replaceAll('\\','/')+' --timeout-ms 1200000 -- tests/scripts/frontend_observability_integration.mjs\n\nEvidence: result.json, fixture logs and parent supervisor state. Containers and anonymous data are removed in finally by default; --keep-containers retains a stopped environment. Logs stream continuously, and a 20-minute watchdog also bounds abnormal exits.\n')
const run=async(exe,args,cwd=root,env=process.env)=>{const c=spawn(exe,args,{cwd,env,windowsHide:true,stdio:['ignore','pipe','pipe']});let s='';c.stdout.on('data',x=>s+=x);c.stderr.on('data',x=>s+=x);const timer=setTimeout(()=>c.kill(),240000);try{const code=await new Promise((resolve,reject)=>{c.once('error',reject);c.once('close',resolve)});appendFileSync(path.join(out,'commands.log'),s);assert.equal(code,0,s.slice(-8000));return s.trim()}finally{clearTimeout(timer)}}
const d=args=>run(docker,['--context','desktop-linux',...args])
const wait=async(name,fn)=>{const until=Date.now()+120000;let error;while(Date.now()<until){try{const r=await fn();if(r)return r}catch(e){if(e instanceof assert.AssertionError)throw e;error=e}await new Promise(r=>setTimeout(r,500))}throw Error(name+': '+error?.stack)}
const port=async()=>{const s=net.createServer();await new Promise(r=>s.listen(0,'127.0.0.1',r));const p=s.address().port;await new Promise(r=>s.close(r));return p}
const check=async(name,fn)=>{await fn();report.checks.push(name);say('PASS '+name);await save()}
const files=async directory=>{let all=[];for(const row of await readdir(directory,{withFileTypes:true})){const p=path.join(directory,row.name);if(row.isDirectory())all.push(...await files(p));else all.push(p)}return all}
const sources=(await files(path.join(root,'server_go/internal/base',pkg))).filter(f=>/frontend|handler\.go$|service\.go$|types\.go$|notification\.go$/.test(f))
if(qadmin&&selectedRuntimes.includes('rust'))sources.push(...(await files(path.join(root,'server_rust/crates/mod_monitor/src'))).filter(f=>f.includes('frontend_')))
if(qadmin&&selectedRuntimes.includes('nest'))sources.push(...(await files(path.join(root,'server/src/modules/monitor'))).filter(f=>f.includes('frontend_')||/monitor\.(entities|dto)\.ts$/.test(f)))
sources.push(fileURLToPath(import.meta.url),path.join(root,qadmin?'server_data/shared/mysql/init.sql':'server_go/migrations/mysql/003_frontend_observability.sql'),path.join(root,qadmin?'server_data/shared/clickhouse/clickhouse_ddl.sql':'server_go/migrations/clickhouse/002_frontend_observability.sql'))
if(qadmin)sources.push(path.join(root,'tests/fixtures/frontend_observability/wire.json'),path.join(root,'tests/fixtures/frontend_observability/canonical_numbers.json'))
for(const name of selectedRuntimes)for(const entry of fixtureRecipes[name]?.sources||[]){const location=path.resolve(root,entry);const stat=await(await import('node:fs/promises')).stat(location);if(stat.isDirectory())sources.push(...(await files(location)).filter(file=>/\.(py|php|rb|cs|java|kt|swift|c|cpp|h|hpp)$/.test(file)));else sources.push(location)}
if(argument('--runtime-config'))sources.push(path.resolve(root,argument('--runtime-config')))
const fingerprint=async()=>Object.fromEntries(await Promise.all(sources.map(async p=>[path.relative(root,p).replaceAll('\\','/'),hash(await readFile(p))])))
let db,redis,nest,chService,service,source,goChild,rustChild,endpoint={},mysqlPort,redisPort,chPorts
const children=[]
const start=(name,exe,args,env,cwd)=>{const c=spawn(exe,args,{cwd,env,windowsHide:true,stdio:['ignore','pipe','pipe']});for(const s of[c.stdout,c.stderr])s.on('data',x=>appendFileSync(path.join(out,name+'.log'),x));c.on('error',e=>appendFileSync(path.join(out,name+'.log'),e.stack));children.push(c);report.children.push({name,pid:c.pid});return c}
try{
  report.sourceHashes=await fingerprint()
  assert.equal(await run(go,['env','GOHOSTOS']),'windows')
  const binary=path.join(out,'frontend.test.exe')
  await run(go,['test','-c','-o',binary,'./internal/base/'+pkg],path.join(root,'server_go'))
  for(const [name,image,ports,env,args] of [
    ['mysql','mysql:8.0',[3306],{MYSQL_ROOT_PASSWORD:'root',MYSQL_DATABASE:owner},['sh','-c','(sleep 1200; kill -TERM 1) & exec docker-entrypoint.sh mysqld --performance-schema=OFF --innodb-buffer-pool-size=128M --max-connections=50 --skip-log-bin']],
    ['redis','redis:8.2',[6379],{},['sh','-c','(sleep 1200; kill -TERM 1) & exec docker-entrypoint.sh redis-server']],
    ['clickhouse','clickhouse/clickhouse-server:latest',[8123,9000],{CLICKHOUSE_USER:'default',CLICKHOUSE_PASSWORD:'root',CLICKHOUSE_DB:owner},['bash','-c','(sleep 1200; kill -TERM 1) & exec /entrypoint.sh']]
  ]){
    const imageId=JSON.parse(await d(['image','inspect',image]))[0].Id
    const args0=['run','-d',...resources.runArgs,'--name',owner+'_'+name,'--restart=no','--memory',name==='mysql'?'1g':name==='redis'?'256m':'2g']
    for(const p of ports)args0.push('-p','127.0.0.1::'+p)
    for(const [k,v]of Object.entries(env))args0.push('-e',k+'='+v)
    const config=path.join(root,'server_data/dev_tools/clickhouse/config.d/zz_dev_local.xml')
    if(name==='clickhouse'&&existsSync(config))args0.push('--mount','type=bind,source='+config+',target=/etc/clickhouse-server/config.d/zz_dev_local.xml,readonly')
    const id=await d([...args0,imageId,...args]),container=resources.track(name,id),info=JSON.parse(await d(['inspect',id]))[0]
    Object.assign(container,{imageId,ports:Object.fromEntries(ports.map(p=>[p,+info.NetworkSettings.Ports[p+'/tcp'][0].HostPort]))});await save()
  }
  mysqlPort=report.containers.find(x=>x.name==='mysql').ports[3306];redisPort=report.containers.find(x=>x.name==='redis').ports[6379];chPorts=report.containers.find(x=>x.name==='clickhouse').ports
  db=await wait('mysql',()=>mysql.createConnection({host:'127.0.0.1',port:mysqlPort,user:'root',password:'root',database:owner,connectTimeout:1500}))
  redis=new Redis({host:'127.0.0.1',port:redisPort})
  const ch=async sql=>{const r=await fetch('http://127.0.0.1:'+chPorts[8123]+'/?database='+owner,{method:'POST',headers:{'X-ClickHouse-User':'default','X-ClickHouse-Key':'root'},body:sql,signal:AbortSignal.timeout(15000)});const s=await r.text();assert.ok(r.ok,s);return s.trim()?s.trim().split('\n').map(x=>{try{return JSON.parse(x)}catch{return x}}):[]}
  await wait('clickhouse',()=>ch('SELECT 1'))
  // These statements are copied directly from the project's canonical DDL, not parallel schemas.
  const sqlText=await readFile(path.join(root,qadmin?'server_data/shared/mysql/init.sql':'server_go/migrations/mysql/001_init.sql'),'utf8')
  const inc=qadmin?'':await readFile(path.join(root,'server_go/migrations/mysql/003_frontend_observability.sql'),'utf8')
  const selected=qadmin?['mon_frontend_config','mon_frontend_alert']:['mon_frontend_config','sys_menu','sys_user','sys_role','sys_user_role','notify_template','notify_message']
  const statements=[...sqlText.matchAll(/CREATE TABLE(?: IF NOT EXISTS)?\s+`?([A-Za-z0-9_]+)`?\s*\([\s\S]*?;/g),...inc.matchAll(/CREATE TABLE(?: IF NOT EXISTS)?\s+`?([A-Za-z0-9_]+)`?\s*\([\s\S]*?;/g)]
  for(const name of selected){const statement=statements.find(x=>x[1]===name);assert.ok(statement,'canonical table '+name);await db.query(statement[0])}
  if(!qadmin){
    for(const statement of inc.replace(/^\s*--.*$/gm,'').split(';').map(s=>s.trim()).filter(Boolean)) if(!statement.startsWith('CREATE TABLE'))await db.query(statement)
    await db.query("INSERT INTO sys_user (user_id,user_name,nick_name,status,del_flag) VALUES (42,'fixture','Fixture','0','0')")
    await db.query("INSERT INTO sys_role (role_id,role_name,role_key,role_sort,status,del_flag) VALUES (1,'Admin','admin',1,'0','0')")
    await db.query('INSERT INTO sys_user_role (user_id,role_id) VALUES (42,1)')
  }
  const ddl=await readFile(path.join(root,qadmin?'server_data/shared/clickhouse/clickhouse_ddl.sql':'server_go/migrations/clickhouse/002_frontend_observability.sql'),'utf8')
  const chCreates=[...ddl.matchAll(/CREATE TABLE IF NOT EXISTS\s+[^\s]*mon_frontend_[^\s]*\s*\([\s\S]*?;/g)].map(x=>x[0].replace(/(?:`?__DB__`?|xbyb_prod|xbyb_dev)\./g,owner+'.'))
  assert.equal(chCreates.length,3)
  for(const stmt of [...new Set(chCreates)])await ch(stmt)
  for(const [id,p]of [[42,['monitor:frontend:list','monitor:frontend:edit']],[43,['monitor:frontend:list']],[44,[]],[45,['*:*:*']]]){await redis.set(prefix+'admin:permissions:'+id,JSON.stringify(p));await redis.set(prefix+'admin:role_keys:'+id,JSON.stringify(['admin']))}
  const env={...process.env,APP_ENV:'development',DISABLE_CRON:automaticRuntime==='nest'||automaticRuntime==='rust'?'false':'true',JWT_SECRET:owner+'-jwt',DB_HOST:'127.0.0.1',DB_PORT:String(mysqlPort),DB_USER:'root',DB_PASSWORD:'root',DB_DATABASE:owner,REDIS_HOST:'127.0.0.1',REDIS_PORT:String(redisPort),REDIS_DB:'0',REDIS_PASSWORD:'',CLICKHOUSE_URL:'http://127.0.0.1:'+chPorts[8123],CLICKHOUSE_USER:'default',CLICKHOUSE_PASSWORD:'root',CLICKHOUSE_DATABASE:owner}
  const goPort=await port();endpoint.go='http://127.0.0.1:'+goPort
  goChild=start('go',binary,['-test.run','^TestFrontendObservabilityHTTPFixture$','-test.v','-test.timeout','10m'],{...env,FRONTEND_FIXTURE_BACKGROUND:automaticRuntime==='go'?'1':'0',FRONTEND_TEST_MYSQL_DSN:'root:root@tcp(127.0.0.1:'+mysqlPort+')/'+owner+'?parseTime=true&loc=UTC',FRONTEND_TEST_REDIS_ADDR:'127.0.0.1:'+redisPort,FRONTEND_TEST_CH_DSN:'clickhouse://default:root@127.0.0.1:'+chPorts[9000]+'/'+owner,FRONTEND_TEST_GO_PORT:String(goPort)},path.join(root,'server_go'))
  if(qadmin&&selectedRuntimes.includes('nest')){
    Object.assign(process.env,env)
    const nr=createRequire(path.join(root,'server/package.json'));nr('reflect-metadata')
    nr('ts-node').register({project:path.join(root,'server/tsconfig.json'),transpileOnly:true,compilerOptions:{module:'CommonJS',moduleResolution:'Node10',target:'ES2022',rootDir:'.',ignoreDeprecations:'6.0'}})
    nr('tsconfig-paths').register({baseUrl:path.join(root,'server'),paths:{'src/*':['src/*']}})
    const {DataSource}=nr('typeorm'),{MonFrontendConfig,MonFrontendAlert}=nr(path.join(root,'server/src/modules/monitor/monitor.entities.ts'))
    source=new DataSource({type:'mysql',host:'127.0.0.1',port:mysqlPort,username:'root',password:'root',database:owner,timezone:'Z',entities:[MonFrontendConfig,MonFrontendAlert],synchronize:false});await source.initialize()
    const {ClickHouseService}=nr(path.join(root,'server/src/shared/clickhouse.service.ts'));chService=new ClickHouseService();await chService.onModuleInit()
    const {FrontendObservabilityService}=nr(path.join(root,'server/src/modules/monitor/frontend_observability.service.ts'))
    const {FrontendObservabilityController,frontendTelemetryCors,frontendTelemetryBodyParser}=nr(path.join(root,'server/src/modules/monitor/frontend_observability.controller.ts'))
    service=new FrontendObservabilityService(source.getRepository(MonFrontendConfig),redis,chService,source.getRepository(MonFrontendAlert))
    const {Module,ValidationPipe}=nr('@nestjs/common'),{NestFactory,Reflector}=nr('@nestjs/core'),{map}=nr('rxjs/operators'),express=nr('express')
    const {RolePermissionAuthGuard}=nr(path.join(root,'server/src/common/guards.ts'))
    class FixtureModule{};Module({controllers:[FrontendObservabilityController],providers:[{provide:FrontendObservabilityService,useValue:service}]})(FixtureModule)
    nest=await NestFactory.create(FixtureModule,{logger:['error'],bodyParser:false});nest.setGlobalPrefix('api')
    nest.use(frontendTelemetryCors(service,'/api'));nest.use('/api/monitor/frontend/events',frontendTelemetryBodyParser);nest.use(express.json())
    nest.use((r,s,next)=>{if(r.method==='POST'&&r.path==='/api/monitor/frontend/events')return next();const id=({'Bearer fixture-admin':42,'Bearer fixture-read':43,'Bearer fixture-none':44,'Bearer fixture-tenant':45})[r.headers.authorization];if(!id)return s.status(401).end();r.user={userId:id,tenantId:id===45?9:0};next()})
    nest.useGlobalGuards(new RolePermissionAuthGuard(new Reflector(),redis));nest.useGlobalPipes(new ValidationPipe({transform:true,whitelist:true}));nest.useGlobalInterceptors({intercept:(_,next)=>next.handle().pipe(map(data=>({code:200,data})))})
    nest.getHttpAdapter().getInstance().post('/api/fixture/maintain',async(_,res)=>{try{await service.maintain();res.json({code:200})}catch(e){res.status(500).json({error:e.stack})}})
    await nest.listen(0,'127.0.0.1');endpoint.nest=await nest.getUrl()+'/api'
  }
  if(qadmin&&selectedRuntimes.includes('rust')){
    const rustPort=await port(),deps=path.join(root,'server_rust/target/debug/deps'),exes=(await readdir(deps)).filter(x=>/^qadmin_mod_monitor-.*\.exe$/.test(x))
    assert.ok(exes.length,'build Rust fixture before running')
    const stats=await Promise.all(exes.map(async name=>({name,mtime:(await import('node:fs/promises')).stat(path.join(deps,name)).then(s=>s.mtimeMs)})))
    for(const s of stats)s.mtime=await s.mtime;stats.sort((a,b)=>b.mtime-a.mtime)
    rustChild=start('rust',path.join(deps,stats[0].name),['frontend_http_fixture','--ignored','--nocapture'],{...env,API_GLOBAL_PREFIX:'/api-rust',FRONTEND_FIXTURE_PORT:String(rustPort)},path.join(root,'server_rust'));endpoint.rust='http://127.0.0.1:'+rustPort+'/api-rust'
  }
  for(const name of selectedRuntimes.filter(name=>!['go','nest','rust'].includes(name))){
    const recipe=fixtureRecipes[name],listenPort=await port(),expand=value=>String(value).replaceAll('{root}',root).replaceAll('{port}',String(listenPort))
    const executable=expand(recipe.executable),cwd=path.resolve(root,recipe.cwd)
    const classpath=recipe.classpathFile?[...(recipe.classpath||[]).map(p=>path.join(cwd,p)),(await readFile(path.join(cwd,recipe.classpathFile),'utf8')).trim()].join(';'):''
    const runtimeEnv=Object.fromEntries(Object.entries(recipe.env||{}).map(([key,value])=>[key,expand(value).replaceAll('{path}',process.env.PATH||process.env.Path||'')]))
    if(recipe.container){
      const port=8080,containerEnv={...env,...runtimeEnv,DB_HOST:'host.docker.internal',REDIS_HOST:'host.docker.internal',CLICKHOUSE_URL:'http://host.docker.internal:'+chPorts[8123],FRONTEND_FIXTURE_PORT:String(port)}
      const args=['run','-d',...resources.runArgs,'--name',owner+'_'+name,'--restart=no','--memory','1g','-p','127.0.0.1::'+port,'--mount','type=volume,source='+recipe.container.volume+',target=/work,readonly','-w','/work']
      for(const key of Object.keys(env).filter(k=>/^(APP_ENV|DISABLE_CRON|JWT_SECRET|DB_|REDIS_|CLICKHOUSE_)/.test(k)))args.push('-e',key+'='+containerEnv[key])
      for(const key of Object.keys(runtimeEnv))args.push('-e',key+'='+containerEnv[key]);args.push('-e','FRONTEND_FIXTURE_PORT='+port)
      const id=await d([...args,recipe.container.image,'sh','-c','(sleep 1200; kill -TERM 1) & exec /work/.build/debug/App serve --hostname 0.0.0.0 --port 8080'])
      const container=resources.track(name,id)
      const info=JSON.parse(await d(['inspect',id]))[0],published=+info.NetworkSettings.Ports[port+'/tcp'][0].HostPort
      Object.assign(container,{imageId:info.Image,ports:{[port]:published}});await save();endpoint[name]='http://127.0.0.1:'+published+(recipe.prefix||'')
    }else{
      assert.ok(executable.endsWith('.exe'),'Use an explicit Windows executable')
      start(name,executable,recipe.args.map(a=>expand(a).replaceAll('{classpath}',classpath)),{...env,...runtimeEnv,FRONTEND_FIXTURE_PORT:String(listenPort)},cwd)
      endpoint[name]='http://127.0.0.1:'+listenPort+(recipe.prefix||'')
    }
  }
  const api=async(backend,method,route,body,{token='fixture-admin',success=true,origin=new URL(endpoint[backend]).origin}={})=>{const r=await fetch(endpoint[backend]+route,{method,headers:{'Content-Type':'application/json',Origin:origin,...(token?{Authorization:'Bearer '+token}:{})},body:body===undefined?undefined:JSON.stringify(body),signal:AbortSignal.timeout(15000)});const text=await r.text();let result;try{result=JSON.parse(text)}catch{result={text}};if(success)assert.ok(r.ok&&result.code===200,backend+' '+route+': '+text);return{status:r.status,result,data:result.data}}
  for(const b of Object.keys(endpoint)){
    if(fixtureRecipes[b]?.readyPath)await wait(b+' fixture',async()=>{const r=await fetch(new URL(endpoint[b]).origin+fixtureRecipes[b].readyPath,{signal:AbortSignal.timeout(5000)});const data=await r.json();return r.ok&&(data.ready===true||data.code===200)})
    await wait(b,()=>api(b,'GET','/monitor/frontend/config'))
  }
  await redis.set(prefix+'admin:role_keys:43',JSON.stringify(['observer']))
  await redis.set(prefix+'admin:role_keys:44',JSON.stringify(['observer']))
  await redis.set(prefix+'admin:role_keys:99002',JSON.stringify(['observer']))
  await redis.set(prefix+'admin:role_keys:99003',JSON.stringify(['observer']))
  report.endpoints=endpoint
  const now=Date.now()-120000,event=(id,value,patch={})=>({id,occurredAt:now,updatedAt:now,metric:'INP',value,sampleClass:'baseline',sampleRate:1,route:'/accounts',action:'refresh',device:'desktop',browser:'Chrome',pageSize:100,status:200,capabilities:['event'],...patch})
  const send=(b,events,extra={},options)=>api(b,'POST','/monitor/frontend/events',{project,app:'admin',environment:'production',release:'test-v1',sessionId:'fixture-session',events,...extra},options)
  const maintain=async()=>{for(let i=0;i<5;i++){for(const b of Object.keys(endpoint)){if(b==='rust'||fixtureRecipes[b]?.maintainPath){const target=fixtureRecipes[b]?.maintainPath||'/fixture/maintain';const r=await fetch(new URL(endpoint[b]).origin+target,{method:'POST',headers:{Authorization:'Bearer fixture-admin'}});assert.ok(r.ok,await r.text())}else await api(b,'POST','/fixture/maintain',{})}}}
  const runtimes=Object.keys(endpoint),writer=runtimes.at(-1)
  const config=(await api('go','GET','/monitor/frontend/config')).data
  if(automaticRuntime||selectedRuntimes.some(name=>fixtureRecipes[name]?.automaticMaintenance))await check('native startup maintenance rolls up without manual trigger',async()=>{
    const automatic=automaticRuntime||selectedRuntimes.find(name=>fixtureRecipes[name]?.automaticMaintenance)
    await send(automatic,[event('auto-startup',123,{route:'/automatic-startup',pageSize:0})])
    await wait('automatic maintenance',async()=>(await api('go','GET','/monitor/frontend/summary?route=/automatic-startup')).data.total===1)
  })
  config.alerts.minSamples=2;config.projects.push({id:'other',name:'Other',enabled:true,origins:['https://other.example']})
  await check('configuration round trip and real platform/permission rejection',async()=>{
    await api('go','PUT','/monitor/frontend/config',config)
    for(const b of runtimes){assert.deepEqual((await api(b,'GET','/monitor/frontend/config')).data,config,b+' config');await api(b,'GET','/monitor/frontend/config',undefined,{token:'fixture-read'});assert.notEqual((await api(b,'PUT','/monitor/frontend/config',config,{token:'fixture-read',success:false})).result.code,200,b+' read-only token may not configure');assert.notEqual((await api(b,'GET','/monitor/frontend/config',undefined,{token:'fixture-none',success:false})).result.code,200,b+' permissionless token may not read');if(qadmin)assert.notEqual((await api(b,'GET','/monitor/frontend/config',undefined,{token:'fixture-tenant',success:false})).result.code,200,b+' tenant may not read platform data')}
  })
  if(qadmin)await check('canonical thresholds preserve shared alert hash and reject string-valued policies',async()=>{
    const sample=JSON.parse(await readFile(path.join(root,'tests/fixtures/frontend_observability/canonical_numbers.json'),'utf8')).signatureCase
    for(const b of runtimes){
      const bad={...config,alerts:{...config.alerts,minSamples:'20'}}
      assert.notEqual((await api(b,'PUT','/monitor/frontend/config',bad,{success:false})).result.code,200,b+' accepted a string policy')
      await api(b,'PUT','/monitor/frontend/config',sample.config)
      for(const reader of runtimes)await api(reader,'GET','/monitor/frontend/config')
      if(!['go','rust'].includes(b)){
        const raw=JSON.stringify(sample.config).replace('"windowMinutes":15','"windowMinutes":15.0').replace('"minSamples":20','"minSamples":20.0').replace('"consecutiveWindows":2','"consecutiveWindows":2.0')
        const response=await fetch(endpoint[b]+'/monitor/frontend/config',{method:'PUT',headers:{'Content-Type':'application/json',Authorization:'Bearer fixture-admin'},body:raw});assert.ok(response.ok,b+' rejects valid integer-valued JSON numbers')
        await api('go','GET','/monitor/frontend/config')
      }
      await send(b,[event('canonical-'+b,1,{route:'/canonical',pageSize:0})])
      if(b==='rust'||fixtureRecipes[b]?.maintainPath){const r=await fetch(new URL(endpoint[b]).origin+(fixtureRecipes[b]?.maintainPath||'/fixture/maintain'),{method:'POST',headers:{Authorization:'Bearer fixture-admin'}});assert.ok(r.ok,await r.text())}else await api(b,'POST','/fixture/maintain',{})
      assert.ok((await redis.get(prefix+'monitor:frontend:alert_round')).startsWith(sample.expectedSha256+':'),b+' changed canonical policy hash')
    }
    await api('go','PUT','/monitor/frontend/config',config);for(const b of runtimes)await api(b,'GET','/monitor/frontend/config')
  })
  if(runtimes.some(name=>name==='c'||name==='cpp'))await check('valid multi-project configuration over 64 KiB round trips without weakening event limits',async()=>{
    const large={...config,projects:Array.from({length:32},(_,i)=>i===0?config.projects[0]:{id:'project'+i,name:'Project '+i,enabled:true,origins:Array.from({length:20},(_,j)=>'https://'+'a'.repeat(50)+'.'+'b'.repeat(50)+'.p'+i+'o'+j+'.example')})}
    assert.ok(Buffer.byteLength(JSON.stringify(large))>65536)
    for(const b of runtimes){await api(b,'PUT','/monitor/frontend/config',large);assert.deepEqual((await api('go','GET','/monitor/frontend/config')).data,large);assert.deepEqual((await api(b,'GET','/monitor/frontend/config')).data,large)}
    await api('go','PUT','/monitor/frontend/config',config);for(const b of runtimes)await api(b,'GET','/monitor/frontend/config')
  })
  await check('Origin preflight and media/body constraints',async()=>{
    for(const b of runtimes){
      const url=endpoint[b]+'/monitor/frontend/events'
      const request=async(label,options)=>{try{return await fetch(url,{...options,signal:AbortSignal.timeout(10000)})}catch(error){throw Error(b+' '+label+': '+error.message+' '+error.cause?.message)}}
      const r=await request('allowed preflight',{method:'OPTIONS',headers:{Origin:'https://other.example','Access-Control-Request-Method':'POST'}});assert.equal(r.status,204);assert.equal(r.headers.get('access-control-allow-origin'),'https://other.example')
      assert.equal((await request('denied preflight',{method:'OPTIONS',headers:{Origin:'https://evil.invalid'}})).status,403)
      assert.equal((await request('media type',{method:'POST',headers:{Origin:new URL(endpoint[b]).origin,'Content-Type':'text/plain'},body:'{}'})).status,415)
      assert.ok([400,413].includes((await request('oversized body',{method:'POST',headers:{Origin:new URL(endpoint[b]).origin,'Content-Type':'application/json'},body:'{"padding":"'+ 'x'.repeat(70000)+'"}'})).status))
    }
  })
  for(const b of runtimes.filter(name=>fixtureRecipes[name]?.earlyBodyLimit))await check(b+' rejects oversized declarations before receiving their body',async()=>{
    const target=new URL(endpoint[b]+'/monitor/frontend/events')
    for(const chunked of [false,true]){
      const response=await new Promise((resolve,reject)=>{let data='';const socket=net.connect(Number(target.port),target.hostname,()=>socket.write('POST '+target.pathname+' HTTP/1.1\r\nHost: '+target.host+'\r\nOrigin: '+target.origin+'\r\nContent-Type: application/json\r\n'+(chunked?'Transfer-Encoding: chunked\r\n\r\n10001\r\n':'Content-Length: 65537\r\n\r\n')));const timer=setTimeout(()=>{socket.destroy();reject(Error(b+' oversized '+(chunked?'chunk declaration':'Content-Length')+' was not rejected before body'))},4000);socket.on('data',part=>{data+=part;if(data.includes('\r\n\r\n')){clearTimeout(timer);socket.destroy();resolve(data)}});socket.on('error',reject)})
      assert.match(response,/^HTTP\/1\.[01] 413 /)
    }
  })
  await check('deduplicated latest vital and diagnostics excluded from population',async()=>{
    const rows=[10,20,30,40].map((v,i)=>event('vital-'+i,v))
    await send('go',rows);await send(writer,rows);await send(writer,[event('vital-0',50,{updatedAt:now+1}),event('diagnostic',9000,{sampleClass:'diagnostic'})]);await maintain()
    let reference
    for(const b of runtimes){const s=(await api(b,'GET','/monitor/frontend/summary?route=/accounts')).data;assert.equal(s.total,1);assert.equal(+s.rows[0].count,4);assert.equal(+s.rows[0].max,50);const d=(await api(b,'GET','/monitor/frontend/events?route=/accounts&sort=value&order=asc&limit=2')).data;assert.deepEqual(d.rows.map(x=>x.value),[20,30]);if(reference)assert.deepEqual(s.rows,reference);else reference=s.rows}
  })
  await check('capability names and metric semantics stay portable across backends',async()=>{
    const fields=['rawRetentionDays','hourlyRetentionDays','rawMaxHours','histogramRelativeError','histogramResolutionMs','clsResolution','source','aggregationIntervalSeconds','aggregationLagSeconds','releaseTruncated','trendTruncated','timeRange']
    const select=data=>Object.fromEntries(fields.map(field=>{assert.ok(Object.hasOwn(data.capabilities,field),'missing capability '+field);return[field,data.capabilities[field]]}))
    const reference=select((await api('go','GET','/monitor/frontend/summary?route=/accounts')).data)
    for(const b of runtimes)assert.deepEqual(select((await api(b,'GET','/monitor/frontend/summary?route=/accounts')).data),reference,b+' capability contract differs')
  })
  if(qadmin)await check('raw normalization, optional defaults and metadata match every native runtime',async()=>{
    const cases=JSON.parse(await readFile(path.join(root,'tests/fixtures/frontend_observability/wire.json'),'utf8')).cases
    for(const testCase of cases){
      let expected
      for(const b of runtimes){
        const id='wire-'+testCase.name+'-'+b
        await send(b,[{id,occurredAt:now,updatedAt:now,...testCase.event}],{release:'wire-'+id})
        const data=(await api('go','GET','/monitor/frontend/events?release=wire-'+id)).data
        assert.equal(data.rows.length,1)
        const {id:storedId,release,...record}=data.rows[0]
        assert.equal(storedId,id);assert.equal(record.unknownField,undefined)
        if(expected)assert.deepEqual(record,expected,b+' differs for '+testCase.name);else expected=record
        for(const reader of runtimes){const other=(await api(reader,'GET','/monitor/frontend/events?release=wire-'+id)).data;assert.deepEqual(other.rows,data.rows,reader+' read projection differs')}
      }
    }
  })
  await check('updated grouping removes stale hour dimensions',async()=>{
    await send('go',[event('vital-0',60,{updatedAt:now+2,route:'/moved'})]);await maintain()
    for(const b of runtimes){assert.equal(+(await api(b,'GET','/monitor/frontend/summary?route=/accounts')).data.rows[0].count,3);assert.equal(+(await api(b,'GET','/monitor/frontend/summary?route=/moved')).data.rows[0].count,1)}
  })
  await check('pageSize populations and HTTP baseline failure denominator',async()=>{
    await send(writer,[event('size',300,{pageSize:500}),event('http-ok',100,{route:'/http',metric:'http',status:200}),event('http-fail',200,{route:'/http',metric:'http',status:500}),event('http-extra',9000,{route:'/http',metric:'http',status:500,sampleClass:'diagnostic'})]);await maintain()
    for(const b of runtimes){assert.equal(+(await api(b,'GET','/monitor/frontend/summary?pageSize=500')).data.rows[0].count,1);const row=(await api(b,'GET','/monitor/frontend/summary?metric=http')).data.rows[0];assert.equal(+row.count,2);assert.equal(+row.errorCount,1);assert.equal(+row.errorRate,.5)}
  })
  await check('global sorting pagination and 1000/1001 limit boundary',async()=>{
    for(const b of runtimes){for(const view of ['events','summary']){await api(b,'GET','/monitor/frontend/'+view+'?limit=1000');assert.notEqual((await api(b,'GET','/monitor/frontend/'+view+'?limit=1001',undefined,{success:false})).result.code,200)}for(const sort of ['pageSize','errorRate','errorCount']){const all=(await api(b,'GET','/monitor/frontend/summary?sort='+sort+'&order=desc')).data.rows;const stitched=[];for(let i=1;i<=all.length;i++)stitched.push(...(await api(b,'GET','/monitor/frontend/summary?sort='+sort+'&order=desc&limit=1&page='+i)).data.rows);assert.deepEqual(stitched,all)}}
  })
  await check('registered project and environment isolation',async()=>{
    await send(writer,[event('other',123)],{project:'other'},{origin:'https://other.example'});await send(writer,[event('dev',321)],{environment:'development'});await maintain()
    for(const b of runtimes){assert.equal(+(await api(b,'GET','/monitor/frontend/summary?project=other')).data.rows[0].count,1);assert.equal(+(await api(b,'GET','/monitor/frontend/summary?environment=development')).data.rows[0].count,1)}
  })
  await check('HTTP 200 application/body failures preserve HTTP status but count as failure',async()=>{
    await send(writer,[event('http-business',100,{route:'/http',metric:'http',status:200,attribution:{phase:'error'}})]);await maintain()
    for(const b of runtimes){const row=(await api(b,'GET','/monitor/frontend/summary?metric=http')).data.rows[0];assert.equal(+row.count,3);assert.equal(+row.errorCount,2);assert.equal(+row.errorRate,2/3)}
  })
  if(qadmin&&endpoint.rust)await check('Rust worker independently counts HTTP 200 business failures',async()=>{
    const route='/http-rust-worker'
    await send('rust',[event('http-rust-worker',100,{route,metric:'http',status:200,attribution:{phase:'error'}})])
    await wait('Rust-only HTTP failure rollup',async()=>{
      const response=await fetch(new URL(endpoint.rust).origin+'/fixture/maintain',{method:'POST',headers:{Authorization:'Bearer fixture-admin'}})
      assert.ok(response.ok,await response.text())
      const row=(await api('go','GET','/monitor/frontend/summary?route='+route)).data.rows[0]
      return row&&+row.count===1&&+row.errorCount===1&&+row.errorRate===1
    })
  })
  await check('raw and hourly TTL plus historical aggregate query',async()=>{
    const tables=await ch("SELECT name,create_table_query FROM system.tables WHERE database='"+owner+"' AND name IN ('mon_frontend_event','mon_frontend_hourly','mon_frontend_hour_commit') FORMAT JSONEachRow");assert.equal(tables.length,3);for(const t of tables)assert.match(t.create_table_query,t.name==='mon_frontend_event'?/toIntervalDay\(30\)/:/toIntervalDay\(180\)/)
    const hour=new Date(Date.now()-40*86400000).toISOString().slice(0,13)+':00:00Z', row={hour,revision:1,project,app:'admin',environment:'production',release:'old',route:'/old',action:'refresh',metric:'INP',device:'desktop',browser:'Chrome',page_size:100,count:40,error_count:0,maximum:100,buckets:[1+Math.floor(Math.log1p(100)/Math.log(1.01))],counts:[40]}
    await ch("INSERT INTO mon_frontend_hourly SETTINGS date_time_input_format='best_effort' FORMAT JSONEachRow\n"+JSON.stringify(row));await ch("INSERT INTO mon_frontend_hour_commit SETTINGS date_time_input_format='best_effort' FORMAT JSONEachRow\n"+JSON.stringify({hour,revision:1}));for(const b of runtimes)assert.equal((await api(b,'GET','/monitor/frontend/summary?hours=1200&release=old')).data.total,1)
  })
  await check('weighted histogram merging across hours does not average percentiles',async()=>{
    await send(writer,Array.from({length:40},(_,i)=>event('weight-fast-'+i,100,{route:'/weighted_fast',occurredAt:now-3600000,updatedAt:now-3600000})),{release:'weighted'})
    await send('go',[event('weight-slow-1',1000,{route:'/weighted_slow'}),event('weight-slow-2',1000,{route:'/weighted_slow'})],{release:'weighted'});await maintain()
    for(const b of runtimes){const row=(await api(b,'GET','/monitor/frontend/summary?release=weighted')).data.releases[0];assert.equal(+row.count,42);assert.ok(+row.p75>=100&&+row.p75<=102)}
  })
  await check('failed hour remains visible, backs off and does not starve later work',async()=>{
    const occurred=now-4*3600000,hour=String(Math.floor(occurred/3600000)*3600)
    await send('go',[event('poison',100,{route:'/poison',occurredAt:occurred,updatedAt:occurred})]);await api('go','POST','/fixture/rebuild-error',{})
    assert.ok(await redis.zscore(prefix+'monitor:frontend:retry',hour));assert.ok(await redis.hget(prefix+'monitor:frontend:rollup_errors',hour))
    await send(writer,[event('healthy-hour',100,{route:'/healthy-hour'})]);await maintain()
    for(const b of runtimes)assert.equal((await api(b,'GET','/monitor/frontend/summary?route=/healthy-hour')).data.total,1)
    await redis.zadd(prefix+'monitor:frontend:retry',0,hour);await maintain();assert.equal(await redis.zscore(prefix+'monitor:frontend:retry',hour),null)
    for(const b of runtimes)assert.equal((await api(b,'GET','/monitor/frontend/summary?route=/poison')).data.total,1)
  })
  if(qadmin&&service&&endpoint.rust)await check('expired worker lease and late raw rows cannot publish stale statistics',async()=>{
    await send('nest',[event('fence-first',100,{route:'/fencing'})])
    const original=chService.query.bind(chService);let releaseRead,reachedRead,delayed=false
    const release=new Promise(r=>releaseRead=r), reached=new Promise(r=>reachedRead=r)
    chService.query=async(...args)=>{const result=await original(...args);if(!delayed&&args[0].includes('FROM mon_frontend_event FINAL')&&args[0].includes('bucket LIMIT 100001')){delayed=true;reachedRead();await release}return result}
    const stale=service.maintain()
    try{await Promise.race([reached,new Promise((_,reject)=>setTimeout(()=>reject(Error('rebuild barrier timeout')),10000))]);await send('rust',[event('fence-late',200,{route:'/fencing'})]);await redis.del(prefix+'monitor:frontend:lease');await api('go','POST','/fixture/maintain',{})}finally{releaseRead();await stale;chService.query=original}
    for(const b of runtimes){const row=(await api(b,'GET','/monitor/frontend/summary?route=/fencing')).data.rows[0];assert.equal(+row.count,2);assert.equal(+row.max,200)}
  })
  await check('Redis revision reset cannot strand newer hourly data',async()=>{
    const [before]=await ch('SELECT max(revision) AS r FROM mon_frontend_hour_commit FORMAT JSONEachRow');await redis.del(prefix+'monitor:frontend:revision');await send(writer,[event('after-reset',700,{route:'/after-reset'})]);await maintain()
    const until=Date.now()+30000;let after,visible=false
    do{[after]=await ch('SELECT max(revision) AS r FROM mon_frontend_hour_commit FORMAT JSONEachRow');visible=(await api('go','GET','/monitor/frontend/summary?route=/after-reset')).data.total===1;if(BigInt(after.r)>BigInt(before.r)&&visible)break;await new Promise(resolve=>setTimeout(resolve,250))}while(Date.now()<until)
    assert.ok(BigInt(after.r)>BigInt(before.r)&&visible,JSON.stringify({before,after,visible,redisRevision:await redis.get(prefix+'monitor:frontend:revision'),lease:await redis.get(prefix+'monitor:frontend:lease'),dirty:await redis.zrange(prefix+'monitor:frontend:dirty',0,-1,'WITHSCORES'),retry:await redis.zrange(prefix+'monitor:frontend:retry',0,-1,'WITHSCORES'),errors:await redis.hgetall(prefix+'monitor:frontend:rollup_errors')}));for(const b of runtimes)assert.equal((await api(b,'GET','/monitor/frontend/summary?route=/after-reset')).data.total,1)
  })
  if(qadmin)await check('late samples, shared alert state, dedup and recovery',async()=>{
    config.alerts.minSamples=20;await api('go','PUT','/monitor/frontend/config',config);for(const b of runtimes)await api(b,'GET','/monitor/frontend/config')
    const width=config.alerts.windowMinutes*60000,end=Math.floor(Date.now()/width)*width,rows=[]
    for(let w=1;w<=2;w++)for(let i=0;i<20;i++)rows.push(event('alert-'+w+'-'+i,500,{route:'/alert',occurredAt:end-w*width+1000,updatedAt:end-w*width+1000}))
    await send('go',rows.filter((_,i)=>i%20!==19));await maintain();assert.equal((await db.query("SELECT COUNT(*) n FROM mon_frontend_alert"))[0][0].n,0)
    await send(writer,rows.filter((_,i)=>i%20===19));await maintain();let stored=(await db.query('SELECT * FROM mon_frontend_alert'))[0];assert.equal(stored.length,1);assert.equal(stored[0].state,'breach');await maintain();assert.equal((await db.query('SELECT COUNT(*) n FROM mon_frontend_alert'))[0][0].n,1)
    await send(writer,rows.map(r=>({...r,value:20,updatedAt:Date.now()})));await maintain();stored=(await db.query('SELECT * FROM mon_frontend_alert'))[0];assert.equal(stored[0].state,'healthy');for(const b of runtimes)assert.equal((await api(b,'GET','/monitor/frontend/alerts')).data.rows[0].state,'healthy')
  })
  if(!qadmin)await check('station inbox stores late breach once then recovery, never a healthy initial notice',async()=>{
    config.alerts.minSamples=20;await api('go','PUT','/monitor/frontend/config',config)
    const width=config.alerts.windowMinutes*60000,end=Math.floor(Date.now()/width)*width,rows=[]
    for(let w=1;w<=2;w++)for(let i=0;i<20;i++)rows.push(event('alert-'+w+'-'+i,500,{route:'/alert',occurredAt:end-w*width+1000,updatedAt:end-w*width+1000}))
    await send('go',rows.map(r=>({...r,id:'healthy-'+r.id,route:'/healthy',value:10})));await maintain()
    const notices=async()=>(await db.query("SELECT * FROM notify_message WHERE template_code='frontend_performance'"))[0]
    assert.equal((await notices()).length,0)
    await send('go',rows.filter((_,i)=>i%20!==19));await maintain();assert.equal((await notices()).length,0)
    await send('go',rows.filter((_,i)=>i%20===19));await maintain();assert.equal((await notices()).length,1);assert.ok((await notices())[0].template_content.includes('持续超标'))
    await maintain();assert.equal((await notices()).length,1)
    await send('go',rows.map(r=>({...r,value:20,updatedAt:Date.now()})));await maintain();assert.equal((await notices()).length,2);assert.ok((await notices()).some(r=>r.template_content.includes('已恢复')))
  })
  await check('obsolete snapshot cleanup preserves latest committed and in-flight revisions',async()=>{
    const hour=Math.floor((now-3600000)/3600000)*3600
    const [commit]=await ch('SELECT revision FROM mon_frontend_hour_commit FINAL WHERE hour=toDateTime('+hour+",'UTC') FORMAT JSONEachRow")
    assert.ok(commit)
    const [latest]=await ch('SELECT * FROM mon_frontend_hourly FINAL WHERE hour=toDateTime('+hour+",'UTC') AND revision="+commit.revision+' FORMAT JSONEachRow')
    const old=BigInt(commit.revision)-1n,building=BigInt(commit.revision)+100000n
    await ch('INSERT INTO mon_frontend_hourly FORMAT JSONEachRow\n'+JSON.stringify({...latest,revision:String(old)})+'\n'+JSON.stringify({...latest,revision:String(building)}))
    await redis.del(prefix+'monitor:frontend:cleanup_round');await maintain()
    await wait('snapshot deletion',async()=>{const [row]=await ch('SELECT count() AS n FROM mon_frontend_hourly WHERE hour=toDateTime('+hour+",'UTC') AND revision="+old+' FORMAT JSONEachRow');return +row.n===0})
    const kept=await ch('SELECT revision FROM mon_frontend_hourly WHERE hour=toDateTime('+hour+",'UTC') GROUP BY revision FORMAT JSONEachRow")
    assert.ok(kept.some(r=>String(r.revision)===String(commit.revision)));assert.ok(kept.some(r=>String(r.revision)===String(building)))
    for(const b of runtimes){const row=(await api(b,'GET','/monitor/frontend/summary?release=weighted')).data.releases[0];assert.equal(+row.count,42)}
  })
  for(const name of selectedRuntimes.filter(name=>fixtureRecipes[name])){
    const log=await readFile(path.join(out,name+'.log'),'utf8').catch(()=> '')
    assert.doesNotMatch(log,/Exception in ASGI application|Unhandled exception|Fatal error|Response content longer than Content-Length/,name+' emitted an unhandled runtime error')
  }
  report.status='passed'
}catch(error){report.status='failed';report.error=error.stack;process.exitCode=1;console.error(error.stack)}
finally{
  try{await nest?.close()}catch{}
  try{await chService?.onModuleDestroy()}catch{}
  try{await source?.destroy()}catch{}
  try{await redis?.quit()}catch{}try{await db?.end()}catch{}
  for(const c of children)if(c.exitCode==null)c.kill()
  if(!await resources.cleanup())report.status='failed'
  report.sourceHashesAfter=await fingerprint();report.sourceFilesChanged=Object.keys(report.sourceHashes).filter(p=>report.sourceHashes[p]!==report.sourceHashesAfter[p]);report.sourceStable=!report.sourceFilesChanged.length
  if(!report.sourceStable){report.status='failed';process.exitCode=1}
  await save();say(report.status+' '+report.checks.length+' checks '+out)
}

