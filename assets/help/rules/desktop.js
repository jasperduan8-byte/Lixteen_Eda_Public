// SPDX-License-Identifier: GPL-3.0-or-later
// The board (not a previous UI snapshot) owns net identities, layer geometry and limits.
function hydrate(board) {
    try { return readBoardState(board); }
    catch(error) {
        const panel = document.createElement('div');
        panel.className = 'wrap';
        document.body.replaceChildren(panel);
        const article = document.createElement('article');
        const title = document.createElement('h2'), hint=document.createElement('p'), open=document.createElement('button');
        title.textContent='需要核对工程规则';
        hint.textContent=error.message;
        open.className='primary';open.textContent='打开高级设置';open.onclick=()=>send('advanced');
        panel.style.display='block';article.append(title,hint,open);panel.append(article);send('ready');
        throw error;
    }
}
function readBoardState(board) {
    const old = board.saved;
    const m = old ? structuredClone(old) : {
        poly:{}, assign:{}, pairs:{}, clearTypes:[], widths:[], vias:[], paths:[], z:[], tune:[],
        ignorePads:false, advanced:false, grid:Array(15).fill(board.lim[1]),
        creep:false, crp:1, seq:1, options:{}, areaName:board.areas[0] || ''
    };
    m.lim = board.lim.slice();
    m.stack = structuredClone(board.stack);
    if(old && !diffGeometry(old.stack,m.stack)) m.stack.from = old.stack.from;
    const previous = new Map((old?.nets || []).map(n=>[n.name,n]));
    const groups = new Map((old?.cls || []).map((n,i)=>[i?n.name:board.classes[0].name,n]));
    const incoming = new Map(board.nets.map(n=>[n.name,n]));
    const ordered = (old?.nets || []).filter(n=>incoming.has(n.name)).map(n=>incoming.get(n.name))
        .concat(board.nets.filter(n=>!previous.has(n.name)));
    // Never re-target an indexed rule silently after a schematic update.
    if(old && (old.nets.some((n,i)=>ordered[i]?.name!==n.name) ||
       old.cls.some((c,i)=>i && !board.classes.some(g=>g.name===c.name)))) {
        throw Error('有网络或网络类被删除、改名。请先在高级设置核对已有规则。');
    }
    const classes = board.classes.slice().sort((a,b)=>{
        const rank=c=>c===board.classes[0] ? -1 : old?.cls.findIndex(x=>x.name===c.name)+1 || 1e9;
        return rank(a)-rank(b);
    });
    m.cls = classes.map((c,i)=>{
        const prev=groups.get(c.name), w=c.width>0?c.width:board.classes[0].width;
        const row = prev ? structuredClone(prev) : {
            name:i?c.name:'默认',color:/^#[\da-f]{6}$/i.test(c.color)&&c.color!=='#000000'?c.color:'#677886',
            w:i && !(c.width>0)?null:[Math.max(.000001,Math.min(Math.max(board.lim[0],.000001),w)),Math.max(.000001,w),null],
            v:null
        };
        row.origin=c.name;
        if(prev && c.width>0 && row.lastWidth!==undefined && c.width!==row.lastWidth) {
            row.w=[Math.max(.000001,Math.min(board.lim[0],c.width)),c.width,null];delete row.widthID;
        }
        if(!prev || (prev.lastVia && JSON.stringify(prev.lastVia)!==JSON.stringify([c.dia,c.drill]))) {
            const size=[c.dia,c.drill];
            if(!i || size.every(x=>x>0)){
                let found=m.vias.find(v=>v.size.every((x,k)=>x===size[k]));
                if(!found){
                    found={id:'v'+m.seq++,name:!m.vias.length?'默认':c.name+' · '+size.join('/'),size};
                    m.vias.push(found);
                }
                row.v=found.id;
            }
        }
        row.lastWidth=c.width;row.lastVia=[c.dia,c.drill];
        return row;
    });
    const classIndex=new Map(classes.map((c,i)=>[c.name,i]));
    m.nets=ordered.map(n=>({
        w:null,v:null,...previous.get(n.name),name:n.name,g:classIndex.get(n.group)??0,
        originClass:n.group,color:n.color||null
    }));
    if(old)for(let i=0;i<m.stack.rows.length;i++){
        const orig=old.stack.rows[i],row=m.stack.rows[i];
        if(row.role==='电源'&&orig?.role==='地')row.role='地';
    }
    return m;
}
function diffGeometry(a,b){
    return JSON.stringify(a.rows)!==JSON.stringify(b.rows)||JSON.stringify(a.mask)!==JSON.stringify(b.mask);
}
function send(action,data={}) {
    const payload = JSON.stringify({action,...data});
    if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.viaRules) {
        window.webkit.messageHandlers.viaRules.postMessage(payload);
    } else {
        window.viaRules.postMessage(payload);
    }
}
let resolveCatalog;
function catalogDone(value){ if(resolveCatalog) resolveCatalog(value);resolveCatalog=null }
function downloadCatalog(signal){
    return new Promise((resolve,reject)=>{
        resolveCatalog=value=>value?resolve(value):reject(Error('未收到有效目录，已保留上次规格。'));
        signal.addEventListener('abort',()=>{resolveCatalog=null;reject(Error('同步超时'))},{once:true});
        send('catalog');
    });
}
function saveFailed(message){
    if($('dialog').open)$('dialog').close();
    let d=modal('规则未应用','<p class="warn">'+esc(message)+'</p>','返回修改',()=>d.close());
}
function advancedSettings(){
    if(!diff(S,saved)){send('advanced');return}
    let d=modal('打开高级设置','<p>继续将放弃本窗口尚未应用的变更。</p>','放弃变更并打开',()=>{d.close();send('advanced')});
}
function compileRules(){
    const lines=[], model=structuredClone(S);
    const msg={model, limits:[],classes:[],nets:[]};
    const text=s=>{
        if(!s || /['"\\\x00-\x1f*?]/.test(s))throw Error('该名称含规则表达式保留字符，请使用高级设置。');
        return "'"+s+"'";
    };
    const mm=x=>{
        if(!Number.isFinite(x)||x<0||x>1000)throw Error('尺寸无效，请核对数值。');
        return x.toFixed(6)+'mm';
    };
    const className=i=>i?S.cls[i].name:board.classes[0].name;
    const nc=(a,i)=>a+'.hasNetclass('+text(className(i))+')';
    const scope=k=>k[0]==='n'?'A.NetName == '+text(obj(k).name):nc('A',+k.slice(1));
    function add(name,cond,body){
        lines.push('(rule "ViaLeap '+(lines.length+1)+' '+name+'"'+
            (cond?' (condition "' + cond +'")':'')+' '+body+')\n');
    }
    function width(w){
        return '(constraint track_width (min '+mm(w[0])+') (opt '+mm(w[1])+')'+(w[2]==null?'':' (max '+mm(w[2])+')')+')';
    }
    S.lim.forEach((v,i)=>{if(v!==saved.lim[i]) msg.limits.push([i,v])});
    if(diff(S.stack,saved.stack))msg.stack=S.stack;
    S.cls.forEach((c,i)=>{
        const orig=saved.cls.find(p=>p.origin===c.origin);
        const k='c'+i, r=rule(k);
        const info={old:c.origin||'',name:className(i)};
        if(i && info.name.toLowerCase()===board.classes[0].name.toLowerCase()) throw Error('默认网络类名称已保留。');
        if(!orig||orig.color!==c.color)info.color=c.color;
        if(!orig||diff(r.w,rule('c'+saved.cls.indexOf(orig),saved).w))info.width=r.w[1];
        if(!orig||diff(r.v,rule('c'+saved.cls.indexOf(orig),saved).v))info.via=r.v;
        if(i && !c.w && !c.widthID && !c.origin)delete info.width;
        if(i && !c.v && !c.origin)delete info.via;
        msg.classes.push(info);
        let row=model.cls[i];
        row.origin=info.name;
        row.lastWidth=info.width??orig?.lastWidth??-1;
        row.lastVia=info.via??orig?.lastVia??[-1,-1];
        if(c.widthID||(c.range&&c.w)||(!i&&diff(c.w,saved.cls[0].w))||i&&c.w){
            row.range=true;add('width',scope(k),width(r.w));
        }
    });
    S.nets.forEach((n,i)=>{
        const old=saved.nets[i], value={name:n.name}, key='n'+i;
        if(n.g!==old.g || S.cls[n.g].origin!==saved.cls[old.g].origin){
            text(n.name);
            value.group=className(n.g);
        }
        if(n.color!==old.color)value.color=n.color||'';
        if(value.group||'color' in value)msg.nets.push(value);
        if(n.w||n.widthID)add('net width',scope(key),width(rule(key).w));
        if(n.v){
            let [dia,hole]=rule(key).v;
            add('net via',scope(key),'(constraint via_diameter (opt '+mm(dia)+')) (constraint hole_size (opt '+mm(hole)+'))');
        }
    });
    const object=(a,i)=>[
        "("+a+".Type == 'Track' || "+a+".Type == 'Arc')",
        "("+a+".Type == 'Pad' && "+a+".Pad_Type == 'SMD')",
        "("+a+".Type == 'Pad' && "+a+".Pad_Type == 'Through-hole')",
        a+".Type == 'Via'",a+".Type == 'Zone'"
    ][i];
    const hasArea=Object.values(S.assign).concat(Object.values(S.pairs)).some(x=>x.zone);
    if(hasArea&&!board.areas.includes(S.areaName))
        throw Error('请先在板上绘制并命名规则区域，再选择对应扇出区。');
    if(S.advanced||Object.keys(S.assign).length||Object.keys(S.pairs).length){
        const byValue=new Map();
        for(let a=0;a<S.cls.length;a++)for(let b=a;b<S.cls.length;b++){
            const pair=S.pairs[pairKey(a,b)],x=gcUse(a),y=gcUse(b);
            if(!S.advanced&&!pair&&!x.board&&!y.board&&!x.zone&&!y.zone)continue;
            const both='(('+nc('A',a)+' && '+nc('B',b)+') || ('+nc('A',b)+' && '+nc('B',a)+'))';
            for(let zone of [false,true]){
                if(zone&&!pair?.zone&&!x.zone&&!y.zone || !zone&&!pair?.board&&!x.board&&!y.board&&!S.advanced)continue;
                let area=zone?" && A.enclosedByArea("+text(S.areaName)+") && B.enclosedByArea("+text(S.areaName)+")":"";
                byValue.clear();
                for(let j=0;j<5;j++)for(let k=0;k<=j;k++){
                    const val=gcValue(a,b,j,k,zone).value;
                    if(!byValue.has(val))byValue.set(val,[]);
                    let cond='('+object('A',j)+' && '+object('B',k)+')';
                    if(j!==k)cond+=' || ('+object('A',k)+' && '+object('B',j)+')';
                    byValue.get(val).push(cond);
                }
                for(let [v,items] of byValue){
                    const test=items.length===15?'':' && ('+items.join(' || ')+')';
                    add(zone?'local spacing':'spacing',both+area+test,'(constraint clearance (min '+mm(v)+'))');
                }
            }
        }
    }
    if(S.creep)add('creepage','','(constraint creepage (min '+mm(S.crp)+'))');
    if(S.ignorePads)add('internal pads',"A.Type == 'Pad' && B.Type == 'Pad' && A.Reference != '' && A.Reference == B.Reference",'(constraint clearance (min -1mm))');
    for(const key of Object.keys(S.poly).sort((a,b)=>a-b)){
        let p=S.poly[key], cond=+key<0?'':nc('A',+key)+' && ';
        for(let j=0;j<3;j++)if(p[j]!=null){
            const token={'热焊盘':'thermal_reliefs','全连接':'solid','不连接':'none'}[p[j]];
            add('pour',cond+object('A',j+1),'(constraint zone_connection '+token+')');
        }
        const pad=cond+"(A.Type == 'Pad' || A.Type == 'Via')";
        if(p[3]!=null)add('spokes',pad,'(constraint thermal_spoke_width (opt '+mm(p[3])+'))');
        if(p[4]!=null)add('thermal gap',pad,'(constraint thermal_relief_gap (min '+mm(p[4])+'))');
    }
    if(diff(saved.z,S.z)||S.z.length&&S.cls.some((c,i)=>c.name!==saved.cls[i]?.name)){
        if(S.z.length){
            const tol=S.z[0].tol;
            if(S.z.some(z=>z.tol!==tol)) throw Error('当前工程共用一项阻抗允许误差，请把各阻抗类的百分比设为一致。');
            if(board.impedance?.rules?.some(r=>!r.id?.startsWith("ViaLeap:"))&&tol!==(board.impedance.drc_tolerance_pct??10))
                throw Error('请先在高级设置中核对工程的阻抗允许误差。');
            msg.zTolerance=tol;
        }
        msg.impedance=S.z.map(z=>({
            id:'ViaLeap:'+z.name, scope_kind:z.scope[0]==='n'?'net':'netclass',
            scope_name:z.scope[0]==='n'?obj(z.scope).name:className(+z.scope.slice(1)),
            is_differential:z.mode==='差分',target_ohms:z.target,preferred_layer:board.layers[z.layer-1],
            preferred_gap_mm:z.gap||0,computed_width_mm:z.w,computed_gap_mm:z.gap||0,enabled:true
        }));
    }
    for(let z of S.z){
        let layer=board.layers[z.layer-1];
        if(S.stack.count!==board.stack.count)throw Error('请先应用层数变化，重新打开后核对阻抗类的参考层。');
        let cond=scope(z.scope)+' && A.Layer == '+text(layer);
        add('impedance geometry',cond,'(constraint track_width (opt '+mm(z.w)+'))'+(z.mode==='差分'?' (constraint diff_pair_gap (opt '+mm(z.gap)+'))':''));
    }
    function point(raw){
        const index=raw.lastIndexOf('.');
        if(index<1)throw Error('请用位号.焊盘号填写端点。');
        return [raw.slice(0,index),raw.slice(index+1)];
    }
    if(diff(saved.tune,S.tune)||diff(saved.paths,S.paths)||S.tune.some(t=>t.scope==='c')&&msg.nets.some(n=>n.group)){
        msg.xgroups=S.tune.map(g=>({
            name:g.name,tolerance_mm:g.tol,viaLeapRules:true,enable_drc:true,
            members:tMembers(g).map(n=>{
                if(g.scope!=='x')return {name:n.name,nets:[n.name]};
                const [src_ref,src_pad]=point(n.start),[dst_ref,dst_pad]=point(n.end);
                const nets=n.nets.map(i=>S.nets[i].name);
                if(board.pins[src_ref]?.[src_pad]!==nets[0]||board.pins[dst_ref]?.[dst_pad]!==nets.at(-1))
                    throw Error('路径端点与板上实际网络不一致，请检查 '+n.name);
                return {name:n.name,src_ref,src_pad,dst_ref,dst_pad,nets,passives:n.parts.map(s=>s.split('.')[0])};
            })
        }));
    }
    msg.rules=lines.join('');
    return msg;
}
