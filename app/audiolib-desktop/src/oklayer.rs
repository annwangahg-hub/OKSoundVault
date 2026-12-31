use super::{Arc,Mutex,Controller,AppWindow,AudioCommand,Ordering,Layer,Fx,MIX_JOB,play_mix,post};
use std::{path::{Path,PathBuf},collections::HashSet};
const EXAMPLES:[&str;4]=["青黑色邪气附着剑刃，墨水流动、羽毛消散，避免科技感和明显乐音，低频克制","重甲士兵踩过碎石，金属碰撞，皮革摩擦，低沉脚步","法术蓄力后爆发，火焰冲击、碎裂、烟尘消散","东方界面奖励，青铜编钟、碰铃、丝绸展开、清亮尾韵"];
const DICT:&[(&str,&str)]=&[
("气流","风声|气流|风噪|空气|air|wind|turbulence|gust|whoosh|swoosh|swish|sweep|掠过"),
("流动","水流|墨水|墨汁|液体|水滴|流水|水花|ink|water|liquid|drip|splash|swirl|bubble"),
("羽毛","羽毛|羽翼|翅膀|纸张|feather|flutter|wing|paper|flap"),
("剑刃","刀|剑|刃|斩|武器|sword|blade|knife|saber|slash|metal scrape|metal_scrape"),
("邪气","邪气|幽灵|呼吸|鬼|耳语|低语|ghost|breath|whisper|haunt|spirit|demon"),
("消散","消散|烟尘|尘埃|散落|dust|release|scatter|debris|dissolve|disperse"),
("脚步","脚步|落脚|踩|走路|footstep|footfall|step|boot|walk|run_"),
("护甲","甲|铠|盔|armor|armour|chainmail|maille|chain|锁链"),
("金属","金属|铁器|metal|steel|clank|iron|clang|rattle"),
("皮革","皮革|皮带|leather|belt|strap|buckle"),
("地面","碎石|砂石|泥土|地面|gravel|stone|dirt|ground|sand|rock"),
("低频","低频|低沉|重低音|隆隆|bass|rumble|sub_|boom|lfe|thud"),
("蓄力","蓄力|聚集|上升|charge|build|riser|rise|powerup"),
("冲击","爆发|冲击|击中|撞击|碰撞|拳|打击|impact|strike|hit|punch|slam|kick|thump"),
("火焰","火焰|燃烧|烈火|fire|flame|burn|blaze"),
("碎裂","碎裂|破碎|碎片|裂开|crack|break|shatter|fragment|smash"),
("法术","法术|魔法|仙气|灵力|magic|spell|arcane|mystic"),
("界面","界面|点击|按钮|ui_|_ui|click|button|tap|select|menu"),
("钟声","编钟|青铜|寺钟|铜钟|bronze|gong|temple|church bell|bell_"),
("细铃","碰铃|铃铛|风铃|清脆|chime|jingle|tinkle|ding|bell"),
("衣料","丝绸|布料|衣服|衣物|披风|丝带|cloth|fabric|silk|cape|clothing|衣袂|foley cloth"),
("奖励","奖励|完成|胜利|成功|reward|success|confirm|win_|collect|achievement"),
("尾韵","尾韵|尾音|余音|空间|混响|tail|reverb|decay|echo|ambience"),
("电流","科技|电子|激光|电流|sci-fi|sci_fi|scifi|laser|digital|synth|electro|robot"),
("爆炸","爆炸|炸裂|爆破|explosion|blast|detonation"),
("雷电","雷电|雷鸣|闪电|thunder|lightning|electric|spark"),
("木质","木头|木质|木门|wood|timber|bamboo|竹"),
("生物","怪物|兽|咆哮|龙吟|creature|roar|growl|monster|beast|dragon"),
("冰霜","冰|霜|雪|ice_|freeze|frost|snow"),
("枪械","枪|弹药|gun|rifle|pistol|bullet|reload|shot_"),
("机械","机械|机关|machine|gear|mech|motor|engine|servo"),
("自然","鸟|森林|自然|树林|bird|forest|nature|leaf|leaves"),
("雨声","雨|rain|storm|drizzle"),
("人声","人声|语音|喊叫|voice|vocal|dialog|shout|scream"),
];
#[derive(Clone,Default)]
struct Clip{path:PathBuf,start:f64,end:f64,why:String}
#[derive(Clone)]
struct Strip{role:String,pool:Vec<Clip>,clip:Option<Clip>,mute:bool,p:[i32;7]}
type Set=Vec<Vec<Strip>>;
fn any(s:&str,words:&str)->bool{words.split('|').any(|x|!x.is_empty()&&s.contains(x))}
fn layout(prompt:&str)->(Vec<(String,Vec<String>)>,Vec<String>,bool){
 let q=prompt.to_lowercase();let mut positive=String::new();let mut deny=Vec::new();
 for part in q.split(['，','。',',',';','；','\n']){
 let mut at=part.len();
 for word in ["不要","避免","排除","去掉","去科技","去乐音","去低频","无科技","无乐音","no ","without ","减少","降低"]{
 if let Some(n)=part.find(word){at=at.min(n)}
 }
 positive+=&part[..at];positive.push(' ');
 let neg=&part[at..];
 if any(neg,"科技|电子|sci|synth"){deny.extend(DICT[23].1.split('|').map(str::to_owned))}
 if any(neg,"乐音|音乐|音调|tonal|music"){deny.extend("音乐|乐音|旋律|tonal|piano|music|melody|musical|synth|chord|note_|marimba|flute".split('|').map(str::to_owned))}
 for (role,terms) in DICT{if neg.contains(role)||any(neg,terms){deny.extend(terms.split('|').map(str::to_owned))}}
 }
 let light=any(&q,"低频克制|不要低频|少低频|去低频|降低低频|低频减少|减少低频|无低频|低频轻|轻薄|no bass");
 if light{deny.extend(DICT[11].1.split('|').map(str::to_owned))}
 let mut ids=Vec::new();
 for (i,(role,terms)) in DICT.iter().enumerate(){
 if (positive.contains(role)||any(&positive,terms))&&!(light&&i==11)&&!deny.iter().any(|n|terms.split('|').any(|k|n==k)){ids.push(i)}
 }
 let fallback=if ids.contains(&7)||ids.contains(&6){[6,7,10,9,8,11]}
 else if ids.contains(&17)||ids.contains(&21){[17,18,19,20,21,22]}
 else if ids.contains(&4)||ids.contains(&1)&&ids.contains(&3){[0,1,2,3,4,5]}
 else if ids.contains(&3){[0,3,8,13,20,22]}
 else if ids.contains(&29){[29,13,30,11,5,22]}
 else if ids.contains(&24)||ids.contains(&25){[12,13,24,11,15,5]}
 else if ids.contains(&27){[27,4,13,11,6,22]}
 else if ids.contains(&1){[1,0,2,5,22,13]}
 else if ids.contains(&31)||ids.contains(&32){[31,32,0,1,22,20]}
 else if ids.contains(&16)||ids.contains(&12){[12,13,14,15,16,5]}
 else{[0,13,20,15,5,22]};
 let mut result=Vec::new();
 if ids.is_empty()&&!positive.trim().is_empty(){
 let keys=positive.split(|c:char|c.is_whitespace()||"、，,。+".contains(c)).filter(|k|!k.is_empty()).take(5).map(str::to_owned).collect();
 result.push(("关键词".to_owned(),keys));}
 for i in fallback.into_iter().chain([0,13,20,15,5,22,2,8,12,16]).chain(0..DICT.len()){
 if ids.len()+result.len()>=6{break}
 if !ids.contains(&i)&&!(light&&i==11)&&!deny.iter().any(|n|DICT[i].1.split('|').any(|k|n==k)){ids.push(i)}
 }
 ids.truncate(6-result.len());
 if fallback[0]==0&&ids.contains(&4)&&ids.contains(&3){ids.sort_by_key(|i|fallback.iter().position(|a|a==i).unwrap_or(7));}
 for i in ids{let (name,t)=DICT[i];let mut keys:Vec<_>=t.split('|').map(str::to_owned).collect();
 keys.sort_by_key(|x|!positive.contains(x));result.push((name.into(),keys))}
 (result,deny,light)
}
fn make(roles:&[(String,Vec<String>)],pools:Vec<Vec<Clip>>,light:bool)->Set{
 (0..3).map(|plan|{
 let mut used=HashSet::new();
 roles.iter().enumerate().map(|(i,(role,_))|{
 let pool=pools[i].clone();
 let clip=pool.iter().cycle().skip(plan).take(pool.len()).find(|x|used.insert(x.path.clone())).cloned();
 let tail=matches!(role.as_str(),"消散"|"尾韵"|"碎裂");
 let hit=matches!(role.as_str(),"冲击"|"脚步"|"剑刃"|"界面"|"爆炸"|"拳脚");
 let hp=if light{160}else{[50,30,110][plan]};
 Strip{role:role.clone(),clip,pool,mute:false,p:[if hit{-5}else{-9-i as i32},[0,-3,3][plan],hp,[18000,12000,19500][plan],if hit{1}else{15},if tail{350}else{85},if tail{280}else if hit{0}else{15*i as i32}]}
 }).collect()}).collect()
}
/// Bound candidate work per synonym. Quoted MATCH parameters keep the prompt
/// literal, including quotes, punctuation and FTS operators.
fn indexed_candidates(conn:&rusqlite::Connection,roles:&[(String,Vec<String>)])->rusqlite::Result<Option<Vec<i64>>>{
 if !conn.query_row("SELECT EXISTS(SELECT 1 FROM sqlite_master WHERE name='audio_search')",[],|r|r.get::<_,bool>(0))?{return Ok(None)}
 let mut files=conn.prepare("SELECT rowid FROM audio_search WHERE audio_search MATCH ?1 LIMIT 80")?;
 let mut dirs=conn.prepare("SELECT f.rowid FROM audio_dir_search d CROSS JOIN audio_dir_runs r CROSS JOIN audio_files f
 WHERE audio_dir_search MATCH ?1 AND r.dir_id=d.rowid AND f.rowid BETWEEN r.lo AND r.hi LIMIT 24").ok();
 let mut ids=Vec::new();
 let mut seen=HashSet::new();
 for (_,terms) in roles{
  for term in terms{
   if !term.chars().any(char::is_alphanumeric)||!seen.insert(term){continue}
   let quoted=format!("\"{}\"",term.replace('"',"\"\""));
   let start=ids.len();
   for id in files.query_map([&quoted],|r|r.get::<_,i64>(0))?{ids.push(id?)}
   if ids.len()-start<24 && (term.len()>=3 || !term.is_ascii()){
    let prefix=format!("{quoted}*");
    for id in files.query_map([&prefix],|r|r.get::<_,i64>(0))?{ids.push(id?)}
   }
   if let Some(stmt)=dirs.as_mut(){
    for id in stmt.query_map([&quoted],|r|r.get::<_,i64>(0))?{ids.push(id?)}
   }
  }
 }
 ids.sort_unstable();ids.dedup();
 Ok(Some(ids))
}

fn search(db:&Path,q:&str)->Result<Set,String>{
 let full=q.strip_prefix("全库：").or_else(||q.strip_prefix("全库:"));
 let q=full.unwrap_or(q).trim();
 if q.is_empty(){return Err("请填写声音描述".into())}
 let (roles,deny,light)=layout(q);
 let conn=rusqlite::Connection::open_with_flags(db,rusqlite::OpenFlags::SQLITE_OPEN_READ_ONLY).map_err(|e|e.to_string())?;
 let ids=if full.is_some(){None}else{indexed_candidates(&conn,&roles).map_err(|e|e.to_string())?};
 let mut sql=String::from("SELECT file_path,filename,duration,coalesce(user_tags,'')||' '||coalesce(source_tags_text,'')||' '||coalesce(bwf_description,'')||' '||coalesce(user_notes,'') FROM audio_files WHERE missing=0 AND duration>0");
 if let Some(ids)=ids{
  if ids.is_empty(){return Ok(make(&roles,vec![vec![];roles.len()],light))}
  // IDs are SQLite integers only. No user content enters this SQL.
  sql.push_str(" AND rowid IN (");
  sql.push_str(&ids.iter().map(i64::to_string).collect::<Vec<_>>().join(","));
  sql.push_str(") ORDER BY rowid");
 }
 let mut cmd=conn.prepare(&sql).map_err(|e|e.to_string())?;
 let mut cur=cmd.query([]).map_err(|e|e.to_string())?;
 // Query boosts are invariant across every candidate in a full-library search.
 let weighted:Vec<Vec<_>>=roles.iter().map(|(_,terms)|terms.iter()
    .map(|word|(word,if q.contains(word){8}else{0})).collect()).collect();
 let mut best=vec![Vec::<(i32,Clip)>::new();roles.len()];
 while let Some(row)=cur.next().map_err(|e|e.to_string())?{
 let Ok(path)=row.get::<_,String>(0)else{continue};
 let name=row.get::<_,String>(1).unwrap_or_default().to_lowercase();
 let meta=row.get::<_,String>(3).unwrap_or_default().to_lowercase();
 let folder=Path::new(&path).parent().and_then(Path::file_name).unwrap_or_default().to_string_lossy().to_lowercase();
 if deny.iter().any(|x|name.contains(x)||meta.contains(x)||folder.contains(x)){continue}
 let dur=row.get::<_,f64>(2).unwrap_or_default();
 if !dur.is_finite()||dur<=0.{continue}
 for (i,terms) in weighted.iter().enumerate(){
 let mut score=0;let mut why="";
 for &(word,bonus) in terms{
 let pts=if name.contains(word){9}else if meta.contains(word){5}else if folder.contains(word){2}else{continue};
 if why.is_empty(){why=word}
 score+=pts+bonus;
 }
 if score==0{continue}
 let list=&mut best[i];if list.len()==32&&list.last().unwrap().0>=score{continue}
 let pos=list.partition_point(|(value,_)|*value>=score);
 list.insert(pos,(score,Clip{path:PathBuf::from(&path),start:0.,end:dur.min(8.),why:why.into()}));
 list.truncate(32);
 }}
 drop(cur);drop(cmd);drop(conn);
 let mut exists=std::collections::HashMap::new();
 let pools=best.into_iter().map(|v|v.into_iter().map(|(_,c)|c).filter(|c|*exists.entry(c.path.clone()).or_insert_with(||c.path.is_file())).collect()).collect();
 Ok(make(&roles,pools,light))
}

fn show(ui:&AppWindow,bank:&Set,n:usize){
 let rows=bank[n].iter().enumerate().map(|(j,s)|{
 let p=s.p;
 let (name,note)=match &s.clip{
 Some(c)=>(c.path.file_name().unwrap_or_default().to_string_lossy().into_owned(),format!("{} · {:.2}s",c.why,c.end-c.start)),
 None=>("暂无匹配 · 可用选区补入".to_owned(),format!("{} 个候选",s.pool.len()))};
 let params=vec![format!("{} dB",p[0]),format!("音高 {:+}",p[1]),format!("低切 {}",p[2]),format!("高切 {}",p[3]),format!("起音 {}",p[4]),format!("收尾 {}",p[5]),format!("延迟 {}",p[6])];
 crate::DesignRow{short:s.role.as_str().into(),matched:s.clip.is_some(),role:format!("0{}  {}",j+1,s.role).into(),file:name.into(),note:note.into(),muted:s.mute,params:std::rc::Rc::new(slint::VecModel::from(params.into_iter().map(slint::SharedString::from).collect::<Vec<_>>())).into()}
 }).collect::<Vec<_>>();
 ui.set_layer_rows(std::rc::Rc::new(slint::VecModel::from(rows)).into());
 ui.set_layer_plan(n as i32);
}
struct State{bank:Set,n:usize,dir:Option<PathBuf>,temp:Option<tempfile::TempDir>,generation:u64}
fn initial()->Set{let (r,_,l)=layout(EXAMPLES[0]);make(&r,vec![vec![];6],l)}
fn chosen(c:&Controller,ui:&AppWindow)->Result<Clip,String>{
 let state=c.slice.lock().unwrap();let Some(s)=state.source.as_ref().filter(|s|!s.remote&&ui.get_waveform_ready())else{return Err("请先选中本地素材，等待波形加载完成".into())};
 if c.selected.lock().unwrap().as_ref().map(|f|f.id)!=Some(s.file.id){return Err("波形切换中，稍后再试".into())}
 let (start,end)=state.selection.as_ref().filter(|k|k.source.file.id==s.file.id).map(|k|(k.range.start_seconds(),k.range.end_seconds())).unwrap_or((0.,s.file.duration.min(8.)));
 if end<=start||end-start>30.{return Err("请框选 30 秒以内的片段".into())}
 Ok(Clip{path:PathBuf::from(&s.file.file_path),start,end,why:"手选".into()})
}
fn tracks(bank:&[Strip],solo:Option<usize>)->Vec<(Layer,u32,String)>{
 bank.iter().enumerate().filter_map(|(i,s)|{
 if solo.map_or(s.mute,|k|k!=i){return None}
 let clip=s.clip.as_ref()?;let p=s.p;
 let mut fx=Fx{path:clip.path.clone(),fade:true,cuts:p[2] as u128|((p[3] as u128)<<16),..Default::default()};
 fx.pro.attack=p[4] as f32;fx.pro.release=p[5] as f32;
 let name=format!("{} {} · {}",i+1,s.role,clip.path.file_stem().unwrap_or_default().to_string_lossy());
 Some((Layer{fx,start:clip.start,end:clip.end,gain:p[0] as f32,pitch:p[1] as f32},p[6] as u32,name))
 }).collect()
}
fn render(input:Vec<(Layer,u32,String)>,volume:Option<f32>)->Result<(PathBuf,Option<tempfile::TempDir>),String>{
 let temp=if volume.is_some(){Some(tempfile::tempdir().map_err(|e|e.to_string())?)}else{None};
 let dir=if let Some(t)=&temp{t.path().join("monitor")}else{
 let base=PathBuf::from(std::env::var_os("LOCALAPPDATA").ok_or("无法定位导出目录")?).join("AudioLibEdits").join("OKLayer");
 std::fs::create_dir_all(&base).map_err(|e|e.to_string())?;
 base.join(format!("Layer-{}",uuid::Uuid::new_v4()))};
 let mix=audiolib_audio::layers::render_design(input,&dir,volume)?;
 Ok((mix,temp))
}
#[path="reaper_project.rs"] mod reaper_project;
fn send(dir:&Path)->Result<(),String>{
 open_reaper(&dir.join("Layers.rpp"))
}
pub(super) fn open_reaper(file:&Path)->Result<(),String>{
 if !file.is_file(){return Err("未找到导出的 REAPER 工程".into())}
 let mut candidates=vec![];
 for key in ["ProgramW6432","ProgramFiles","ProgramFiles(x86)"]{
 if let Some(base)=std::env::var_os(key){for sub in ["REAPER (x64)","REAPER"]{candidates.push(PathBuf::from(&base).join(sub).join("reaper.exe"));}}}
 if let Some(base)=std::env::var_os("LOCALAPPDATA"){
 if let Ok(p)=std::fs::read_to_string(PathBuf::from(base).join("AudioLibEdits/REAPER-Dock.txt")){candidates.insert(0,PathBuf::from(p.trim()).join("reaper.exe"))}}
 let exe=candidates.into_iter().find(|p|p.is_file()).ok_or("未定位 REAPER，请从导出目录打开 RPP 工程")?;
 let request=std::env::temp_dir().join(format!("OKSoundVault-{}.lua",uuid::Uuid::new_v4()));
 reaper_project::launch(&exe,file,&request)
}
pub(super) fn bind(c:Arc<Controller>,ui:&AppWindow){
 let state=Arc::new(Mutex::new(State{bank:initial(),n:0,dir:None,temp:None,generation:c.library_generation.load(Ordering::Acquire)}));
 ui.on_layer_example(|i| EXAMPLES.get(i as usize).copied().unwrap_or_default().into());
 ui.on_layer_action(move|op,id|{
 let Some(ui)=c.ui.upgrade()else{return};
 let mut s=state.lock().unwrap();
 let note=|msg:&str|ui.set_layer_status(msg.into());
 let generation=c.library_generation.load(Ordering::Acquire);
 if s.generation!=generation{ui.set_layer_result_query("".into());s.generation=generation;s.bank=initial();s.n=0;show(&ui,&s.bank,0);note("素材库已切换，请重新生成");}
 if op==99||op==5{MIX_JOB.fetch_add(1,Ordering::SeqCst);play_mix(None);s.temp=None;note("已停止试听");return}
 if op==0{show(&ui,&s.bank,s.n);return}
 if op==8{if let Some(dir)=&s.dir{if std::process::Command::new("explorer.exe").arg(dir).spawn().is_err(){note(&dir.display().to_string())}}else{note("请先导出组合")}return}
 if ui.get_layer_busy(){note("正在处理，请稍候");return}
 if c.remote_read_only(){note("OKLayer 目前支持本地素材库");return}
 let id=id as usize;
 if op==1{
 let prompt=ui.invoke_description_display(ui.get_query());
 let q=prompt.trim().to_lowercase();
 if q.is_empty(){note("请描述声音或点击一组示例");return}
 if q.len()>2048{note("请缩短描述");return}
 MIX_JOB.fetch_add(1,Ordering::SeqCst);play_mix(None);s.temp=None;
 let db=c.provider().database_path().to_owned();
 let weak=c.ui.clone();let state=state.clone();let ctl=c.clone();
 ui.set_layer_busy(true);note("正在检索当前素材库的文件名、标签和描述…");
 std::thread::spawn(move||{
 let start=std::time::Instant::now();
 let result=search(&db,&q);
 let seconds=start.elapsed().as_secs_f32();
 post(weak,move|ui|{
 ui.set_layer_busy(false);
 if generation!=ctl.library_generation.load(Ordering::Acquire)||!ui.get_layer_open()||ui.invoke_description_display(ui.get_query())!=prompt{ui.set_layer_status("描述或素材库已变化，请重新生成".into());return}
 match result{Ok(bank)=>{
 let hit=bank[0].iter().filter(|l|l.clip.is_some()).count();
 ui.set_layer_result_query(prompt);
 let mut s=state.lock().unwrap();s.bank=bank;s.n=0;show(&ui,&s.bank,0);
 ui.set_layer_status(format!("匹配 {hit} / 6 层 · {seconds:.2} 秒").into());}
 Err(e)=>ui.set_layer_status(format!("检索失败：{e}").into())}
 });});return}
 if op==3{s.n=id;show(&ui,&s.bank,id);note("已切换方案，点击「试听组合」播放当前设置");return}
 let n=s.n;
 if op>=11{
 let Some(l)=s.bank[n].get_mut(id)else{return};
 match op{
 11=>{
 let mut options=l.pool.clone();
 options.retain(|x|!s.bank[n].iter().any(|a|a.clip.as_ref().is_some_and(|p|p.path==x.path)));
 if options.is_empty(){note("没有更多未使用的匹配素材，可手动加入选区");return}
 let k=(uuid::Uuid::new_v4().as_u128() as usize)%options.len();
 s.bank[n][id].clip=Some(options.swap_remove(k));s.bank[n][id].mute=false;note("已随机替换，可点击独听");}
 12=>match chosen(&c,&ui){Ok(clip)=>{l.clip=Some(clip);l.mute=false;note("已放入所选素材或波形选区")},Err(e)=>{note(&e);return}},
 13=>{l.mute=!l.mute;note("已修改静音状态")},
 20..=33=>{let j=((op-20)/2)as usize;let step=[1,1,20,500,5,20,10][j];
 l.p[j]=(l.p[j]+if op%2==0{-step}else{step}).clamp([-48,-12,0,1500,0,0,0][j],[6,12,1000,20000,500,2000,3000][j]);note("已调整参数，重新试听生效");}
 _=>return}
 show(&ui,&s.bank,n);return}
 if !matches!(op,4|6|7|10){return}
 let list=tracks(&s.bank[n],(op==10).then_some(id));
 if list.is_empty(){note("没有可用的声音，请生成方案或加入选区");return}
 let preview=op==4||op==10;
 let ticket=MIX_JOB.fetch_add(1,Ordering::SeqCst)+1;play_mix(None);s.temp=None;
 if preview{c.command(AudioCommand::Pause);}
 let volume=preview.then_some(ui.get_volume().clamp(0.,1.));
 let weak=c.ui.clone();let state=state.clone();let ctl=c.clone();
 ui.set_layer_busy(true);note(if preview{"正在生成试听…"}else{"正在导出混音、分轨与 REAPER 工程…"});
 std::thread::spawn(move||{
 let result=render(list,volume);
 post(weak,move|ui|{
 ui.set_layer_busy(false);
 let mut s=state.lock().unwrap();
 if preview&&(ticket!=MIX_JOB.load(Ordering::SeqCst)||!ui.get_layer_open()||generation!=ctl.library_generation.load(Ordering::Acquire)||volume!=Some(ui.get_volume().clamp(0.,1.))){ui.set_layer_status("试听已取消，按当前设置重新试听".into());return}
 let status=match result{
 Ok((path,Some(t)))=>if play_mix(Some(&path)){s.temp=Some(t);if op==10{"正在独听单层".to_string()}else{"正在试听当前组合".to_string()}}else{"无法播放，请检查系统输出".to_string()},
 Ok((path,None))=>{let dir=path.parent().unwrap();s.dir=Some(dir.to_owned());
 if op==7{send(dir).map(|_|"已请求 REAPER 在新标签打开分轨工程".to_string()).unwrap_or_else(|e|format!("已导出 · {e}"))}
 else{format!("已导出 · {}",dir.display())}},
 Err(e)=>format!("生成失败：{e}")};
 ui.set_layer_status(status.into());
 });});
 });
}
