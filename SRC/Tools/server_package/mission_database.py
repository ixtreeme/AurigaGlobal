"""Dedicated Mission schema installation. No gameplay hooks or legacy data deletion."""
import copy
import re

TABLES = ('mission_engine_schema', 'mission_engine_packages', 'mission_engine_definitions',
          'mission_engine_characters', 'mission_engine_checkpoint_refs', 'mission_engine_operations',
          'mission_engine_action_outbox', 'mission_engine_reward_ledger', 'mission_engine_item_awards',
          'mission_engine_resource_plans', 'mission_engine_resource_heads', 'mission_engine_resource_effects')
MIGRATIONS = ('2026-10-25_mission_engine_persistence.sql', '2026-10-25_mission_engine_actions.sql',
              '2026-10-25_mission_engine_item_awards.sql', '2026-10-25_mission_engine_resource_plans.sql',
              '2026-10-26_mission_engine_resource_effects.sql')


def identifier(value):
    if (not isinstance(value, str) or not re.fullmatch(r'[A-Za-z0-9_]{1,64}', value)
            or value.lower() in ('mysql', 'information_schema', 'performance_schema', 'sys')):
        raise ValueError('Mission database must use a non-system, simple SQL identifier')
    return '`' + value + '`'


def connection(config):
    # Database is the future canonical reward writer; its role overrides matter.
    shared = config['common']['sql']
    override = config.get('database', {}).get('sql', {})
    player = dict(shared.get('player', {}), **override.get('player', {}))
    mission = dict(player, database='mission')
    mission.update(shared.get('mission', {}))
    mission.update(override.get('mission', {}))
    identifier(mission.get('database'))
    for name in ('player', 'account', 'common', 'log'):
        other = dict(shared.get(name, {}), **override.get(name, {}))
        if mission['database'].lower() == str(other.get('database', '')).lower():
            raise ValueError('Mission must use a separate database')
    if (mission.get('host'), mission.get('port') or 3306) != (player.get('host'), player.get('port') or 3306):
        raise ValueError('Mission and player must use the same MariaDB endpoint')
    return copy.deepcopy(mission), player


def install_sql(db_folder, name):
    """Fully qualify every owned table; no USE or connection-context switching.

    The checked-in migrations remain the single source of the table layouts.
    Only trusted table tokens from our explicit set are rewritten, never values.
    """
    database = identifier(name)
    parts = ['CREATE DATABASE IF NOT EXISTS ' + database +
             ' DEFAULT CHARACTER SET utf8mb4 COLLATE utf8mb4_bin;']
    pattern = re.compile(r'\b(' + '|'.join(TABLES) + r')\b')
    for filename in MIGRATIONS:
        source = (db_folder / 'migrations' / filename).read_text(encoding='utf-8-sig')
        # Comments are not needed in the executable assembly; avoid qualifying prose.
        source = '\n'.join(line for line in source.splitlines() if not line.lstrip().startswith('--'))
        parts.append(pattern.sub(lambda match: database + '.`' + match[0] + '`', source))
    return '\n\n'.join(parts) + '\n'


def legacy_check(player):
    # Refuse a fresh empty target when an earlier experimental installation
    # exists in player. Moving existing Mission data needs a reviewed migration.
    identifier(player)
    names = ','.join("'" + table + "'" for table in TABLES)
    return ('SELECT id FROM ' + identifier(player) + '.`player` LIMIT 0;\n' +
            "SELECT COUNT(*) FROM information_schema.TABLES WHERE TABLE_SCHEMA='" +
            player + "' AND TABLE_NAME IN (" + names + ');')


def dungeon_sql(db_folder, player):
    database = identifier(player)
    folder = db_folder / 'migrations' / 'dungeon'
    return '\n'.join((folder / name).read_text(encoding='utf-8-sig').replace('player.', database + '.')
                     for name in ('001_dungeon_ui.sql', '002_dungeon_mission_progress.sql'))


def dungeon_roles(config):
    """Resolve the actual gameplay connections, including per-core overrides."""
    sections = [config.get('database', {}).get('sql', {})]
    defaults = config.get('game_defaults', {}).get('sql', {})
    for core in config.get('game_servers', {}).values():
        sections.append({key: dict(defaults.get(key, {}), **core.get('sql', {}).get(key, {}))
                         for key in ('mission', 'player')})
    seen = set()
    for section in sections:
        target, player = connection({'common': config['common'], 'database': {'sql': section}})
        for role, conn in [('mission', target), ('player', player)]:
            identity = (role, conn['host'], conn.get('port') or 3306, conn['user'], player['database'])
            if identity not in seen:
                seen.add(identity)
                yield role, conn, player['database']


def dungeon_grants(role, database, username, host):
    if not username or not host or '\x00' in username + host:
        raise ValueError('Invalid dungeon SQL account')
    literal = lambda value: "'" + value.replace("'", "''") + "'"
    account = literal(username) + '@' + literal(host)
    rights = [('run', 'SELECT'), ('member', 'SELECT, UPDATE (mission_delivered)')] if role == 'mission' else [
        ('run', 'SELECT, INSERT, UPDATE (id)'), ('member', 'SELECT, INSERT, UPDATE (experience, yang_delta)'),
        ('loot', 'SELECT, INSERT, UPDATE (count)')]
    return "SET SESSION sql_mode='NO_BACKSLASH_ESCAPES';\n" + '\n'.join(
        'GRANT ' + privileges + ' ON ' + identifier(database) + '.`dungeon_ui_' + table + '` TO ' + account + ';'
        for table, privileges in rights)


def check_dungeon_rights(role, database):
    schema = identifier(database) + '.dungeon_ui_'
    if role == 'mission':
        return ('SELECT r.id, m.run_id, m.mission_mode FROM ' + schema + 'run r JOIN ' + schema
                + 'member m ON r.id=m.run_id LIMIT 0;\nUPDATE ' + schema
                + 'member SET mission_delivered=mission_delivered WHERE FALSE;')
    return '\n'.join('INSERT INTO ' + schema + table + ' SELECT * FROM ' + schema + table
                     + ' WHERE FALSE ON DUPLICATE KEY UPDATE ' + update + ';'
                     for table, update in [('run', 'id=VALUES(id)'),
                                           ('member', 'experience=VALUES(experience),yang_delta=VALUES(yang_delta)'),
                                           ('loot', 'count=VALUES(count)')])


def local_grants(target, player, account=None, host='127.0.0.1', create_user=True):
    """Provision the mission writer through an administrative connection."""
    for value in (target.get('user'), target.get('password')):
        if not isinstance(value, str) or '\x00' in value:
            raise ValueError('Invalid Mission SQL credentials')
    account = account or dict(player, database='account')
    literal = lambda value: "'" + value.replace("'", "''") + "'"
    user = literal(target['user']) + '@' + literal(host)
    account_grant = ''
    if (account.get('host'), account.get('port') or 3306) == (target.get('host'), target.get('port') or 3306):
        account_grant = 'GRANT SELECT ON ' + identifier(account['database']) + '.`account` TO ' + user + ';\n'
    typed_tables = ('item_owner_fence','item_storage','item_wallet','item_operation_receipt','item_instance',
                    'item_instance_attribute','item_instance_socket','item_occupied_cell','item_recovery_schedule',
                    'item_book_learning','item_pet_study_cooldown','item_mission_watch','item_mission_event',
                    'item_native_award')
    # Grant existing native tables;
    # never give CREATE just to make a grant against a missing table succeed.
    # Re-running this installer after the typed schema upgrade adds its rights.
    typed_grants = ''
    grants = [(table, 'SELECT,INSERT,UPDATE,DELETE') for table in typed_tables]
    # Guards() reads the release pin and requires visibility of both shape-checked event tables.
    grants.extend((table, 'SELECT') for table in ('item_persistence_format','item_soul_strike_event','item_ammo_shot_event'))
    for table, rights in grants:
        grant = 'GRANT ' + rights + ' ON ' + identifier(player['database']) + '.`' + table + '` TO ' + user
        exists = 'SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA=' + literal(player['database']) + ' AND TABLE_NAME=' + literal(table)
        typed_grants += 'SET @mission_typed_grant=IF(EXISTS(' + exists + '),' + literal(grant) + ",'DO 0');\n"
        typed_grants += 'PREPARE mission_typed_stmt FROM @mission_typed_grant; EXECUTE mission_typed_stmt; DEALLOCATE PREPARE mission_typed_stmt;\n'
    typed_grants += 'GRANT SELECT ON `protos`.* TO ' + user + ';\n'
    create = ('CREATE USER IF NOT EXISTS ' + user + ' IDENTIFIED BY ' + literal(target['password']) + ';\n'
              if create_user else '')
    return ("SET SESSION sql_mode='NO_BACKSLASH_ESCAPES';\n" + create +
            'GRANT SELECT,INSERT,UPDATE,DELETE ON ' +
            identifier(target['database']) + '.* TO ' + user + ';\nGRANT SELECT,UPDATE ON ' +
            identifier(player['database']) + '.`player` TO ' + user + ';\n' + account_grant + typed_grants +
            dungeon_grants('mission', player['database'], target['user'], host))
