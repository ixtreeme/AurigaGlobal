"""Dedicated crowd accounts and owner-process telemetry for the isolated runner."""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import subprocess
import time


def seed_crowd(package, prepared, fixture, fixture_path, output):
    owner=json.loads((package/'run/mariadb/owner.json').read_text())
    assert Path(owner['package']).resolve()==package and owner['port']==prepared['sql_port']!=3307
    cmd=[str(Path(owner['binary_dir'])/'mariadb.exe'),
         '--defaults-extra-file='+str(package/'run/mariadb/admin.cnf'),
         '--protocol=tcp','--host=127.0.0.1','--port='+str(owner['port']),
         '--batch','--raw','--skip-column-names']
    def query(sql):
        value=subprocess.run(cmd,input=sql.encode(),capture_output=True,creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
        if value.returncode:
            (output/'crowd-seed-error.private.log').write_bytes(value.stderr)
            raise RuntimeError('Owned crowd seed failed; see private log')
        return value.stdout.decode().strip()
    assert Path(query('SELECT @@datadir;')).resolve()==(package/'run/mariadb/data').resolve()
    assert re.fullmatch('[0-9a-f]{8}',fixture['CrowdToken'])
    count=int(fixture['CrowdMaxCount']);assert 2<=count<=400 and count%2==0
    counts=fixture['CrowdCounts'];assert counts==sorted(set(counts)) and all(2<=n<=count and n%2==0 for n in counts)
    source=int(fixture['Accounts'][0]['Pid']);template=int(fixture['PrivateTemplateIndex'])
    assert 0<template<10000
    # The ordinary fixture seeder already verified the dedicated template
    # character/account pair. Verify it here as well before copying a row.
    assert query(f"SELECT name FROM player.player WHERE id={source}")==fixture['Accounts'][0]['Name']
    prefix='codexvis'+fixture['CrowdToken'];name_prefix='L'+fixture['CrowdToken']
    assert query("SELECT COUNT(*) FROM common.gmlist WHERE mName LIKE '"+name_prefix+"%'")=='0'
    cols=query("SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA='player' AND TABLE_NAME='player' AND EXTRA NOT LIKE '%auto_increment%' AND EXTRA NOT LIKE '%GENERATED%' ORDER BY ORDINAL_POSITION").splitlines()
    assert cols and all(re.fullmatch('[a-zA-Z0-9_]+',c) for c in cols)
    names=','.join('`'+c+'`' for c in cols)
    # Check all dedicated identities once, then seed in one connection. Spawning
    # a SQL client per row would dominate setup time for a 400-player cohort.
    existing={}
    rows=query("SELECT a.login,a.id,p.id,p.name FROM account.account a LEFT JOIN player.player p ON p.account_id=a.id WHERE a.login LIKE '"+prefix+"%'")
    for row in rows.splitlines() if rows else []:
        login,aid,pid,name=row.split('\t');suffix=login[len(prefix):]
        assert suffix.isdigit() and login==prefix+str(int(suffix)) and int(suffix)<400
        assert name==name_prefix+f'{int(suffix):03}' and aid.isdigit() and pid.isdigit()
        assert login not in existing
        existing[login]=(int(aid),int(pid))
    characters=query("SELECT name,id,account_id FROM player.player WHERE name LIKE '"+name_prefix+"%'")
    for row in characters.splitlines() if characters else []:
        name,pid,aid=row.split('\t');suffix=name[len(name_prefix):]
        assert suffix.isdigit() and name==name_prefix+f'{int(suffix):03}'
        assert existing.get(prefix+str(int(suffix)))==(int(aid),int(pid)), 'Crowd name ownership mismatch'
    accounts=[];batch=['START TRANSACTION;']
    for i in range(count):
        login=prefix+str(i);name=name_prefix+f'{i:03}'
        password=fixture['CrowdPassword'];assert re.fullmatch('[a-zA-Z0-9]{16}',password)
        if login in existing:
            account_id,pid=existing[login]
            batch.append(f'SET @crowd_account={account_id}; SET @crowd_player={pid};')
        else:
            override={'account_id':'@crowd_account','name':"'"+name+"'"}
            select=','.join(override.get(c,'src.`'+c+'`') for c in cols)
            batch.append(f"INSERT INTO account.account(login,password,social_id,status,language) VALUES('{login}',PASSWORD('{password}'),'123456789','OK',0); SET @crowd_account=LAST_INSERT_ID(); INSERT INTO player.player({names}) SELECT {select} FROM player.player src WHERE src.id={source}; SET @crowd_player=LAST_INSERT_ID(); INSERT INTO player.player_index(id,pid1,empire,ch) VALUES(@crowd_account,@crowd_player,3,0);")
        x=int(fixture['StartX'])*100+i%10;y=int(fixture['StartY'])*100+i//10
        fields=dict(map_index=template*10000,x=x,y=y,z=0,exit_map_index=template,
                    exit_x=int(fixture['StartX'])*100,exit_y=int(fixture['StartY'])*100,
                    hp=10000,mp=5000,job=0,level=90,level_step=0,st=30,ht=90,dx=30,iq=30,
                    part_base=0,part_main=0,part_hair=0,horse_riding=0,horse_level=0,alignment=0,
                    typed_book_revision=0,skill_group=1,gold=0,gaya=0)
        updates=','.join('`'+k+'`='+str(v) for k,v in fields.items() if k in cols)
        batch.append(f"UPDATE account.account SET status='OK',password=PASSWORD('{password}') WHERE id=@crowd_account AND login='{login}'; UPDATE player.player SET {updates},skill_level=REPEAT(CHAR(0),2550),quickslot=REPEAT(CHAR(0),108) WHERE id=@crowd_player AND account_id=@crowd_account AND name='{name}'; SELECT {i},@crowd_player;")
        accounts.append(dict(Login=login,Password=password,Name=name))
    batch.append('COMMIT;');result=query('\n'.join(batch)).splitlines()
    assert len(result)==count
    for expected,row in enumerate(result):
        index,pid=map(int,row.split('\t'));assert index==expected and pid>0
        accounts[index]['Pid']=pid
    fixture['CrowdAccounts']=accounts
    fixture_path.write_text(json.dumps(fixture,indent=2)+'\n')
    proof=dict(scope='dedicated normal players in verified SQL clone; normal race-0/group-1 starter provisioning, no GM permissions or combat bypass',
               sql_port=owner['port'],private_map=template*10000,players=[dict(pid=a['Pid'],name=a['Name']) for a in accounts])
    (output/'crowd-seed.json').write_text(json.dumps(proof,indent=2)+'\n')


def process_sample(processes):
    """Cumulative CPU seconds and memory for only PIDs created by the runner."""
    if os.name!='nt':return dict(utc_ms=time.time_ns()//1000000,unsupported=True)
    kernel=ctypes.WinDLL('kernel32',use_last_error=True);psapi=ctypes.WinDLL('psapi',use_last_error=True)
    kernel.OpenProcess.argtypes=[wintypes.DWORD,wintypes.BOOL,wintypes.DWORD];kernel.OpenProcess.restype=wintypes.HANDLE
    kernel.CloseHandle.argtypes=[wintypes.HANDLE]
    class Memory(ctypes.Structure):
        _fields_=[('cb',wintypes.DWORD),('PageFaultCount',wintypes.DWORD)]+[(s,ctypes.c_size_t) for s in ['PeakWorkingSetSize','WorkingSetSize','QuotaPeakPagedPoolUsage','QuotaPagedPoolUsage','QuotaPeakNonPagedPoolUsage','QuotaNonPagedPoolUsage','PagefileUsage','PeakPagefileUsage','PrivateUsage']]
    kernel.GetProcessTimes.argtypes=[wintypes.HANDLE,*([ctypes.POINTER(wintypes.FILETIME)]*4)]
    psapi.GetProcessMemoryInfo.argtypes=[wintypes.HANDLE,ctypes.POINTER(Memory),wintypes.DWORD]
    rows=[]
    for name,pid in processes:
        handle=kernel.OpenProcess(0x410,False,pid)
        if not handle:continue
        try:
            create,exit_time,kern,user=[wintypes.FILETIME() for _ in range(4)]
            memory=Memory();memory.cb=ctypes.sizeof(memory)
            if not kernel.GetProcessTimes(handle,ctypes.byref(create),ctypes.byref(exit_time),ctypes.byref(kern),ctypes.byref(user)):continue
            if not psapi.GetProcessMemoryInfo(handle,ctypes.byref(memory),memory.cb):continue
            seconds=lambda v:((v.dwHighDateTime<<32)|v.dwLowDateTime)/10000000
            rows.append(dict(name=name,pid=pid,cpu_seconds=seconds(kern)+seconds(user),working_set=memory.WorkingSetSize,private_bytes=memory.PrivateUsage))
        finally:kernel.CloseHandle(handle)
    return dict(utc_ms=time.time_ns()//1000000,processes=rows)
