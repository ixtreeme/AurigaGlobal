"""Payload-bound snapshots for direct writes, with target and integrity checks."""
import base64,copy,datetime,difflib,gzip,hashlib,json,os,re,secrets
from pathlib import Path
import backend as api


def encoded(value):return json.dumps(value,ensure_ascii=True,sort_keys=True,separators=(',',':')).encode('utf-8')
def digest(value):return hashlib.sha256(value).hexdigest()
def now():return datetime.datetime.now(datetime.timezone.utc).isoformat()


def atomic(path,value):
    temporary=path.with_name(path.name+'.'+secrets.token_hex(8)+'.tmp')
    fd=os.open(temporary,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o600)
    with os.fdopen(fd,'wb') as file:file.write(value);file.flush();os.fsync(file.fileno())
    os.replace(temporary,path)


def target(owner):
    if hasattr(owner,'target_id'):return json.loads(encoded(owner.target_id()))
    return ['local',str(getattr(owner,'root',''))]


def scope(owner):
    profile=getattr(owner,'remote_profile',None)
    if profile:
        import ssh_connection
        return ['remote',profile['id'],ssh_connection.connection_route(profile)]
    return ['local',os.path.normcase(os.path.abspath(str(getattr(owner,'root',''))))]


def directory(owner):
    override=getattr(owner,'change_review_root',None)
    return Path(override) if override else Path(os.environ.get('LOCALAPPDATA',str(Path.home()/'.local/share')))/'AurigaServerManager'/'temporary-changes'


class Stage:
    def __init__(self,path,checksum):self.path=path;self.checksum=checksum;self.audit_error=None

    @classmethod
    def create(cls,owner,title,kind,payload,rows,files=None,*,root=None,persistent=False):
        root=Path(root) if root is not None else directory(owner);root.mkdir(parents=True,exist_ok=True,mode=0o700)
        path=root/(datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S-')+secrets.token_hex(12));path.mkdir(mode=0o700)
        attachments={}
        for name,source in (files or {}).items():
            if not name or Path(name).name!=name or name in ('.','..'):raise api.EditorError('Hibás ideiglenes fájlnév.')
            folder=path/'files';folder.mkdir(exist_ok=True,mode=0o700)
            hasher=hashlib.sha256()
            with open(source['path'],'rb') as original,(folder/name).open('xb') as copy:
                while chunk:=original.read(1024*1024):copy.write(chunk);hasher.update(chunk)
                copy.flush();os.fsync(copy.fileno())
            if hasher.hexdigest()!=source['sha256']:raise api.EditorError('Az előkészített fájl megváltozott. Készíts új összesítőt.')
            attachments[name]=hasher.hexdigest()
        profile=getattr(owner,'remote_profile',None)
        destination=(profile['name']+' · '+profile.get('remote_root','')) if profile else 'Helyi szerver · '+str(getattr(owner,'root',''))
        body=encoded(dict(version=1,target=target(owner),scope=scope(owner),persistent=persistent,destination=destination,title=title,kind=kind,payload=payload,rows=rows,files=attachments))
        checksum=digest(body);atomic(path/'snapshot.json.gz',gzip.compress(body,compresslevel=1,mtime=0))
        atomic(path/'status.json',encoded(dict(version=1,checksum=checksum,state='staged',created_utc=now())))
        return cls(path,checksum)

    def read(self):
        status=json.loads((self.path/'status.json').read_text(encoding='utf-8'))
        with gzip.open(self.path/'snapshot.json.gz','rb') as file:raw=file.read(256*1024*1024+1)
        if len(raw)>256*1024*1024 or status.get('checksum')!=self.checksum or digest(raw)!=self.checksum:
            raise api.EditorError('Az ideiglenes mentés megváltozott. Készíts új mentési összesítőt.')
        body=api.strict_json(raw.decode('utf-8'))
        if body.get('version')!=1:raise api.EditorError('Ismeretlen ideiglenes mentés.')
        return body,status

    def state(self,value,**fields):
        _,status=self.read();status.update(state=value,updated_utc=now(),**fields);atomic(self.path/'status.json',encoded(status))

    def approve(self,owner):
        body,status=self.read()
        if not self.matches(owner,body):raise api.EditorError('Az összesítő másik szerverhez tartozik. Válaszd ki az eredeti célgépet.')
        if status['state']!='staged':raise api.EditorError('Ez a mentés már nem vár jóváhagyásra.')
        self.state('approved',approved_utc=now())

    def begin(self,owner):
        body,status=self.read()
        if not self.matches(owner,body) or status['state']!='approved':
            raise api.EditorError('A mentési művelet nem indítható el ezen a célgépen vagy ebben az állapotban.')
        for name,expected in body.get('files',{}).items():
            hasher=hashlib.sha256()
            with (self.path/'files'/name).open('rb') as file:
                while chunk:=file.read(1024*1024):hasher.update(chunk)
            if hasher.hexdigest()!=expected:raise api.EditorError('Az ideiglenes fájl megváltozott. Készíts új összesítőt.')
        self.state('publishing');return body['payload']

    @staticmethod
    def matches(owner,body):
        return body.get('scope')==scope(owner) if body.get('persistent') else body['target']==target(owner)

    def finish(self,success):
        try:self.state('applied' if success else 'unconfirmed')
        except (OSError,api.EditorError) as error:self.audit_error=str(error)


def publish(stage,owner,writer):
    payload=stage.begin(owner)
    try:result=writer(payload)
    except Exception:stage.finish(False);raise
    stage.finish(True);return result


def request(owner,title,kind,payload,rows,files=None):
    """Prepare the clicked operation immediately; no queue or approval dialog."""
    rows=[tuple(str(value) for value in row) for row in rows]
    if not rows:return None
    stage=Stage.create(owner,title,kind,payload,rows,files)
    stage.approve(owner)
    return stage


def value_text(value):
    if value is None:return 'Nincs'
    if isinstance(value,bool):return 'Igen' if value else 'Nem'
    return json.dumps(value,ensure_ascii=False) if isinstance(value,(dict,list)) else str(value)


def dict_rows(name,before,after,labels=None):
    rows=[];labels=labels or {}
    def visit(left,right,path=()):
        if left==right:return
        if isinstance(left,dict) or isinstance(right,dict):
            a=left if isinstance(left,dict) else {};b=right if isinstance(right,dict) else {}
            for key in dict.fromkeys([*a,*b]):visit(a.get(key),b.get(key),(*path,str(key)))
        elif isinstance(left,list) or isinstance(right,list):
            a=left if isinstance(left,list) else [];b=right if isinstance(right,list) else []
            for index in range(max(len(a),len(b))):visit(a[index] if index<len(a) else None,b[index] if index<len(b) else None,(*path,'%d. sor'%(index+1)))
        else:
            secret=any(api.secret_field(part) or part.casefold() in ('passphrase','private_key','api_key') for part in path)
            rows.append((name,' · '.join(labels.get(part,part.replace('_',' ')) for part in path),'••••••' if secret and left is not None else value_text(left),
                         '••••••' if secret and right is not None else value_text(right)))
    visit(before,after);return rows


def text_rows(name,before,after,is_json=False,labels=None):
    if is_json:
        try:return dict_rows(name,api.strict_json(before),api.strict_json(after),labels)
        except api.EditorError:pass
    rows=[];left=before.splitlines();right=after.splitlines()
    scrub=lambda text:re.sub(r'(?i)((?:password|passphrase|secret|token|api_key)\s*[=:]\s*)[^\r\n]+',r'\1••••••',text)
    for operation,i,j,k,l in difflib.SequenceMatcher(None,left,right).get_opcodes():
        if operation!='equal':rows.append((name,'Szöveg · %d. sortól'%(i+1),scrub('\n'.join(left[i:j])) or 'Nincs',scrub('\n'.join(right[k:l])) or 'Nincs'))
    return rows


def reward_rows(before,tables,containers=None,*,by_target=None,before_model=None,after_model=None):
    """Names and complete reward entry changes; SQL identities stay internal."""
    from reward_catalog import Rewards,target_text,roll_text
    from content_names import item_name,mob_name
    import item_catalog as catalog
    packet=dict(before);packet['live_drops']=dict(before.get('live_drops',{}),tables={name:tables[name] for name in ('mob_drop_group','mob_drop_entry')})
    if containers is not None:packet['live_drops'].update(containers)
    old=Rewards(before,model=before_model);new=Rewards(packet,model=after_model);rows=[]
    def entries(name,left,right,box,left_weighted,right_weighted):
        def identity(row):return (row.get('reward_kind','1'),row.get('item_category_id' if box else 'category_id'),row.get('item_local_id' if box else 'local_id'),row.get('refinement_level','0'))
        def label(row,model,weighted):
            if row is None:return 'Nincs'
            category,local=(row.get('item_category_id'),row.get('item_local_id')) if box else (row['category_id'],row['local_id'])
            kind=str(row.get('reward_kind','1'))
            reward=item_name(model.bases.get((int(category),int(local)),{})) if kind=='1' else {2:'Yang',3:'Tapasztalat',4:'Szörnyidézés',5:'Szörnycsoport idézése',6:'Lassítás',7:'HP-vesztés',8:'Mérgezés',9:'Nincs jutalom'}.get(int(kind),'Jutalom')
            rate='súly '+str(row['weight']) if weighted else 'esély '+catalog.display(row['weight'] if box else row['chance_ppb'],100 if box else catalog.DROP_CHANCE_SCALE)+'%'
            if kind=='1':
                bonus=catalog.display(row.get('rare_attribute_chance_bp','0'),100)+'%'
                if not int(row.get('rare_attribute_chance_bp') or 0):bonus='nincs külön bónuszolás' if box else 'tárgy alapbeállítása'
                result='%s +%s · %s db · %s · bónusszal létrejövés esélye: %s'%(reward,row.get('refinement_level','0'),row['amount'],rate,bonus)
            else:
                amount=row['amount']
                if kind=='4':amount=mob_name(amount)
                elif kind=='7':amount=catalog.display(amount,100)+'% max HP'
                elif kind in ('8','9'):amount=''
                else:amount+=' '+{'2':'Yang','3':'TP','5':'csoport','6':'pont'}.get(kind,'')
                result=' · '.join(part for part in (reward,amount,rate) if part)
            if not box:result+=' · szint %s–%s'%(row['killer_level_min'],row['killer_level_max'])
            return result
        matcher=difflib.SequenceMatcher(None,[identity(row) for row in left],[identity(row) for row in right],autojunk=False)
        for _,a,b,c,d in matcher.get_opcodes():
            for index in range(max(b-a,d-c)):
                l=left[a+index] if a+index<b else None;r=right[c+index] if c+index<d else None
                ltext=label(l,old,left_weighted);rtext=label(r,new,right_weighted)
                if ltext!=rtext:rows.append((name,'Jutalombejegyzés',ltext,rtext))
    for base in old.containers():
        start=len(rows)
        key=(int(base['category_id']),int(base['local_id']));left=old.loot(key);right=new.loot(key)
        if left==right:continue
        name=item_name(base)
        modes={'1':'Egy súlyozott jutalom','2':'Minden bejegyzés külön esélyt kap'}
        if left['pick_mode']!=right['pick_mode']:rows.append((name,'Sorsolás',modes[left['pick_mode']],modes[right['pick_mode']]))
        entries(name,left['entries'],right['entries'],True,left['pick_mode']=='1',right['pick_mode']=='1')
        if by_target is not None:by_target[('container',key)]=rows[start:]
    old_groups={g['group_id']:g for g in old.model.drop_groups()};new_groups={g['group_id']:g for g in new.model.drop_groups()}
    for key in dict.fromkeys([*old_groups,*new_groups]):
        start=len(rows)
        l=old_groups.get(key);r=new_groups.get(key);name=target_text(r or l)
        if not l or not r:rows.append((name,'Droptábla','Meglévő' if l else 'Nincs','Meglévő' if r else 'Törlés'))
        if not l or not r:
            row=r or l
            rules=catalog.DROP_ROLLS[int(row['roll_kind'])]+' · '+roll_text(row)
            rows.append((name,'Sorsolási szabály',rules if l else 'Nincs',rules if r else 'Törlés'))
        if l and r:
            if l['target_kind']!=r['target_kind'] or l['target_value']!=r['target_value']:rows.append((name,'Drop tulajdonosa',target_text(l),target_text(r)))
            if l['roll_kind']!=r['roll_kind']:rows.append((name,'Sorsolás',catalog.DROP_ROLLS[int(l['roll_kind'])],catalog.DROP_ROLLS[int(r['roll_kind'])]))
            for field,title in (('kills_per_drop','Ölések száma jutalmonként'),('minimum_killer_level','Minimum játékosszint')):
                if l[field]!=r[field]:rows.append((name,title,l[field],r[field]))
        left=old.model.drop_group(key)['entries'] if l else [];right=new.model.drop_group(key)['entries'] if r else []
        entries(name,left,right,False,bool(l and l['roll_kind']=='2'),bool(r and r['roll_kind']=='2'))
        if by_target is not None:by_target[('mob',str(key))]=rows[start:]
    return rows
