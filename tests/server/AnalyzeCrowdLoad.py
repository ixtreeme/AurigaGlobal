"""Summarize preserved headless crowd proof, frame CSVs and process samples."""
import argparse
from array import array
import csv
import json
import math
from pathlib import Path


def distribution(values):
    values=sorted(values)
    if not values:return dict(samples=0)
    return dict(samples=len(values),p50=values[math.ceil(.5*len(values))-1],
                p95=values[math.ceil(.95*len(values))-1],p99=values[math.ceil(.99*len(values))-1],maximum=values[-1])


def analyze(root):
    proof=json.loads((root/'result.json').read_text());stack=json.loads((root/'stack.json').read_text())
    assert proof['Success'] and stack['success'] and stack['clean_shutdown']
    assert stack['crowd_private_entry_proof'] and stack['ecs_only_world_proof']
    assert len(list((root/'frames').glob('*.csv')))==3
    frames=[{k:float(v) for k,v in row.items()} for row in csv.DictReader((root/'frames/ch99-core99.csv').open())]
    process=[json.loads(line) for line in (root/'process-samples.jsonl').read_text().splitlines()]
    def usage(name,start,end):
        rows=[(sample['utc_ms'],p) for sample in process if start<=sample['utc_ms']<=end for p in sample.get('processes',[]) if p['name']==name]
        if not rows:return dict(samples=0)
        cores=[];cpu=seconds=0
        for (t,a),(u,b) in zip(rows,rows[1:]):
            if a['pid']!=b['pid'] or u<=t:continue
            duration=(u-t)/1000;delta=b['cpu_seconds']-a['cpu_seconds'];cores.append(delta/duration);cpu+=delta;seconds+=duration
        return dict(samples=len(rows),average_cpu_cores=cpu/seconds if seconds else 0,
                    peak_sampled_cpu_cores=max(cores,default=0),peak_private_mib=max(p['private_bytes'] for _,p in rows)/1048576,
                    peak_working_set_mib=max(p['working_set'] for _,p in rows)/1048576)
    summary=[]
    for phase in proof['Phases']:
        start,end=phase['StartUtcMs'],phase['EndUtcMs'];assert end>start
        selected=[f for f in frames if start<=f['utc_ms']-f['active_ms'] and f['utc_ms']<=end]
        assert selected,(phase['Players'],phase['Name'])
        assert max(f['clients'] for f in selected)>=phase['Players']
        entry=dict(players=phase['Players'],phase=phase['Name'],duration_seconds=(end-start)/1000,
                   frames=len(selected),active_ms=distribution(f['active_ms'] for f in selected),
                   start_gap_ms=distribution(f['gap_ms'] for f in selected),
                   active_over_40ms=sum(f['active_ms']>40 for f in selected),
                   catchup_frames=sum(f['pulses']>1 for f in selected),max_due_pulses=max(f['pulses'] for f in selected),
                   clients_min=min(f['clients'] for f in selected),clients_max=max(f['clients'] for f in selected),
                   phases_ms={name:sum(f[name+'_ms'] for f in selected) for name in ['heartbeat','world','io']},
                   peak_accounted_output_bytes=max(f['buffered_bytes'] for f in selected),
                   peak_single_output_bytes=max(f['largest_buffer'] for f in selected),
                   completion_accounted_written_bytes=sum(f['written_bytes'] for f in selected),
                   server_damage_hits=sum(f['damage_hits'] for f in selected),server_damage=sum(f['damage'] for f in selected),
                   server=usage('ch99-core99',start,end),load_generator=usage('unity-load',start,end),
                   sampled_client_inbox_peak=phase['PeakSampledClientInbox'],received_packets=phase['Packets'],received_bytes=phase['Bytes'])
        if phase['Name']!='idle':
            assert phase['Expected']==phase['Received'] and not phase['Duplicates'] and not phase['Invalid']
            values=array('d');values.frombytes((root/f"latency-{phase['Players']}-{phase['Name']}.f64").read_bytes())
            assert len(values)==phase['Received']
            entry['delivery_ms']=distribution(values);entry['deliveries']=phase['Received']
            for key,field in [('p50','P50'),('p95','P95'),('p99','P99'),('maximum','Maximum')]:
                assert math.isclose(entry['delivery_ms'][key],phase['DeliveryMs'][field],rel_tol=1e-8)
        if phase['Name']=='combat':
            assert phase['MinimumHitsPerAttacker']>0 and entry['server_damage_hits']>0
            entry['sent_attacks']=phase['SentAttacks'];entry['minimum_hits_per_attacker']=phase['MinimumHitsPerAttacker']
        summary.append(entry)
    result=dict(success=True,scope=proof['Scope'],binary_sha256=stack['binary_sha256'],players=proof['VerifiedCounts'],
                definitions=dict(active='Owner frame heartbeat+world+I/O; excludes scheduler idle, trailing rotation/logging and the metric collector',
                    phases='Heartbeat includes events/SQL callbacks/story timers; world includes movement/AI/affects; I/O is owner completion/input dispatch, including command/combat handlers, not dedicated I/O-thread CPU',
                    gap='Frame-start to next frame-start, including idle/overrun',
                    clients='CSV clients counts accepted descriptors, including server peers; the proof and fresh ENTERGAME logs independently verify actual crowd players',
                    output_buffer='Game-owned output retained until completions are accounted; includes in-flight/already-sent bytes, not a pure socket queue',
                    latency='Synchronized burst release to decoded peer receipt, same-host load generator; no renderer',
                    cpu='Cumulative process CPU delta / elapsed seconds; 1.0 is one logical core'),summary=summary)
    (root/'crowd-summary.json').write_text(json.dumps(result,indent=2)+'\n')
    for entry in summary:
        print(entry['players'],entry['phase'],'active_p95_ms',round(entry['active_ms']['p95'],2),
              'delivery_p95_ms',round(entry.get('delivery_ms',{}).get('p95',0),2),
              'cpu_cores',round(entry['server'].get('average_cpu_cores',0),2))
    return result


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('proof',type=Path)
    analyze(parser.parse_args().proof.resolve())
