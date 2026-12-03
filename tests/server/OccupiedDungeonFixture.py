"""Prepare the opt-in Unity dungeon completion quest for the isolated map fixture."""
import argparse
import json
import re
import time
from pathlib import Path


def verify_exit(fixture, config, children, offsets, proof):
    if proof.get('OccupiedDungeonEntries') != 1 or proof.get('OccupiedDungeonExits') != 1:
        raise RuntimeError('Expected one dungeon entrant and one lobby exit')
    actor = re.escape(fixture['Accounts'][0]['Name'])
    ports = {row['network']['port']: name for name, row in config['game_servers'].items()}
    source = ports[fixture['GamePort']]
    target = ports[proof['OccupiedDungeonLobbyPort']]
    if 219 not in config['game_servers'][target]['map_allow']:
        raise RuntimeError('Landing core does not host the dungeon lobby')
    paths = {name: directory / 'log/syslog.txt' for name, _, directory, _ in children}

    def recent(core):
        with paths[core].open('rb') as current:
            current.seek(offsets[(core, 'log/syslog.txt')])
            return current.read().decode(errors='replace')

    lifecycle = re.compile(r'PRIVATE_MAP: (66\d{4}) created.*?ENTERGAME: ' + actor +
                           r' [^\r\n]*\bmap_index \1\b.*?WarpSet ' + actor +
                           r' 535400 1428400 current map \1 target map 219.*?PRIVATE_MAP: \1 destroyed',
                           re.DOTALL)
    landing = re.compile(r'ENTERGAME: ' + actor + r' 535400x1428400x[^\r\n]*\bmap_index 219\b')
    # The source schedules retirement three seconds after the last departure.
    # The lobby can finish login before then, including on another local core.
    deadline = time.monotonic() + 10
    while True:
        match = lifecycle.search(recent(source))
        if match and landing.search(recent(target)):
            return dict(owner=source, instance=int(match[1]), lobby=219, lobby_core=target)
        if time.monotonic() >= deadline:
            raise RuntimeError('Missing dungeon retirement or lobby landing in the fresh server logs')
        time.sleep(0.2)


def build_quest(fixture):
    token = fixture['Token']
    if not re.fullmatch('[a-f0-9]{8}', token) or fixture['Host'] != '127.0.0.1' or fixture['PrivateTemplateIndex'] != 41:
        raise ValueError('Expected the localhost map 41 fixture')
    actor = fixture['Accounts'][0]
    if actor['Name'] != 'Net' + token + '0' or actor['Login'] != 'codexnet' + token + '0' or int(actor['Pid']) <= 0:
        raise ValueError('Unknown dungeon fixture actor')
    name = 'codex_dungeon_' + token
    script = f'''quest {name} begin
 state start begin
  when login with pc.get_player_id() == {int(actor['Pid'])} and pc.get_name() == "{actor['Name']}" begin
   local idx = pc.get_map_index()
   local phase = pc.getqf("phase")
   if phase == 0 and idx >= 410000 and idx < 420000 then
    pc.setqf("phase", 1)
   elseif phase == 1 and idx == 41 then
    pc.setqf("phase", 2)
    timer("{name}_join", 3)
   elseif phase == 2 and idx >= 660000 and idx < 670000 and d.find(idx) then
    pc.setqf("instance", idx)
    pc.setqf("phase", 3)
    server_timer("{name}_exit", 6, idx)
   elseif phase == 3 and idx == 219 then
    timer("{name}_lobby", 2)
   end
  end
  when {name}_join.timer begin
   d.join_cords(66, 3774, 27040)
  end
  when {name}_exit.server_timer begin
   local idx = get_server_timer_arg()
   if d.find(idx) then d.exit_all_lobby(idx, 1) end
  end
  when {name}_lobby.timer begin
   if pc.get_map_index() == 219 then
    pc.setqf("phase", 4)
    syschat("Owned dungeon lobby {token}")
   end
  end
 end
end
'''
    return name, script


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fixture', type=Path, help='owned two-client fixture JSON')
    parser.add_argument('output', type=Path, help='directory for the new Lua source')
    args = parser.parse_args()
    quest, source = build_quest(json.loads(args.fixture.read_text(encoding='utf-8')))
    with (args.output / (quest + '.lua')).open('x', encoding='utf-8') as file:
        file.write(source)
    print(f'Install {quest}.lua under data/quest/Quest/login and add Quest/login/{quest}.lua to quest_list.')
    print('Enable OccupiedDungeonExitRequired on the two-client fixture. Set OccupiedDungeonOtherLobbyPort '
          'to the second local GameServer port that hosts lobby 219 when the lobby also has a public route there.')
