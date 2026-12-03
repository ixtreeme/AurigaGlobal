"""Generate a data overlay for the three-player Unity dungeon objective regression.

Use a stopped, isolated DungeonUiLiveFixture package. Copy the generated data/
over that clone's data/, then publish its quests and apply its DB migrations.
Run Metin2SocialLiveValidator.RunDungeonObjectiveFromCommandLine in the pinned
Editor with OWNED_DUNGEON_CONFIG pointing to the fixture JSON; set
OWNED_DUNGEON_RESTART=yes for the verification after a server restart.
"""
import argparse
import json
import re
import subprocess
from pathlib import Path


def write_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


def objective(node, event, subject):
    return dict(id=node, kind='objective', objective=dict(event=event, subject=subject, goal=1))


def mission_package():
    cases = [('solo', 'dungeon.66.solo'), ('group', 'dungeon.66.group'), ('other', 'dungeon.67.solo')]
    graphs, labels = [], {}
    for mode, subject in cases:
        code = 'qa.objective.' + mode
        nodes = [objective('clear', 'dungeon_completed', subject)]
        if mode == 'group':
            nodes.extend([dict(id='story', kind='sequence', children=['clear', 'report']),
                          objective('report', 'npc_interacted', 'npc.9003')])
        graphs.append(dict(schema=2, mission=code, version=1, root='story' if mode == 'group' else 'clear', nodes=nodes))
        labels[code] = dict(title='title', summary='summary', objectives=[
            dict(node=n['id'], title=n['id']) for n in nodes if n['kind'] == 'objective'])
    hu = dict(title='Kazamatapróba', summary='Teljesítsd a kijelölt kazamatát', clear='Kazamata teljesítése',
              report='Térj vissza a kereskedőhöz')
    return dict(schema=1, package='qa.dungeon.objective', version=1, default_locale='hu', missions=graphs,
                presentation=dict(locales={'hu': hu}, missions=labels))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('package', 'fixture', 'compiler', 'output'):
        parser.add_argument('--' + name, required=True, type=Path)
    parser.add_argument('--tower-finale', action='store_true',
                        help='Spawn boss 1093 on the final floor and let the shipped Démontorony quest complete the run')
    args = parser.parse_args()
    fixture = json.loads(args.fixture.read_text(encoding='utf-8-sig'))
    actors = [int(a['Pid']) for a in fixture['Accounts']]
    if len(actors) != 3 or len(set(actors)) != 3 or min(actors) < 1 or not re.fullmatch('[a-zA-Z0-9]+', fixture['Token']):
        parser.error('Expected three distinct fixture PIDs and an alphanumeric fixture token')
    leader, member, single = actors
    data = args.package.resolve(strict=True) / 'data'
    quest = Path('quest/Quest/system/codex_dungeon_ui_' + fixture['Token'] + '.lua')
    base = (data / quest).read_text(encoding='utf-8')
    # Reuse the guarded real-attack/d.complete quest from DungeonUiLiveFixture.
    # Require the known template so a changed combat probe fails at setup.
    replacements = {
        f'(pc.get_player_id() == {leader} or pc.get_player_id() == {member})':
            f'(pc.get_player_id() == {leader} or pc.get_player_id() == {member} or pc.get_player_id() == {single})',
        f'if pc.get_player_id() == {leader} then': f'if pc.get_player_id() != {member} then',
        f'if pc.get_player_id() != {leader} then': f'if pc.get_player_id() == {member} then',
        f'"codex_live_owner", {leader})': '"codex_live_owner", pc.get_player_id())',
        f'"codex_live_owner") != {leader}': '"codex_live_owner") != pc.get_player_id()',
    }
    complete = 'd.complete(101, 1, 66, "codex_dungeon_ui_fixture")'
    replacements[complete] = complete + '\n   ' + complete
    for before, after in replacements.items():
        if before not in base:
            parser.error('Expected the original DungeonUiLiveFixture quest')
        base = base.replace(before, after)
    if args.tower_finale:
        # Only the original tower script handles the final kill in this variant.
        threshold = '  when 101.kill'
        spawn = 'd.spawn_mob(idx, 101,'
        if base.count(threshold) != 1 or base.count(spawn) != 1:
            parser.error('Expected the original final combat fixture')
        base = base.split(threshold)[0].replace(spawn, 'd.spawn_mob(idx, 1093,') + ' end\nend\n'
    args.output.mkdir(parents=True, exist_ok=False)
    out = args.output / 'data'
    (out / quest).parent.mkdir(parents=True)
    (out / quest).write_text(base, encoding='utf-8')
    public_map = Path('map/metin2_map_main_razor93')
    origin = json.loads((data / public_map / 'setting.json').read_text())['base_position']
    regen = json.loads((data / public_map / 'regen.json').read_text())
    x, y = fixture['X'], fixture['Y']
    regen['regens'].append(dict(type='mob', x=(x-origin[0])//100+1, y=(y-origin[1])//100, range_x=0,
                                range_y=0, z=0, dir=0, time=1, percent=100, count=1, vnum=9003))
    write_json(out / public_map / 'regen.json', regen)
    package = mission_package()
    source = args.output / 'mission.json'
    write_json(source, package)
    subprocess.run([args.compiler, 'compile', source, out / 'typed_missions.aurmission'], check=True)
    write_json(out / 'typed_mission_runtime.json', dict(version=1, package='typed_missions.aurmission', missions=[
        dict(code=g['mission'], version=1, npc_race=9003, min_level=1) for g in package['missions']]))


if __name__ == '__main__':
    main()
