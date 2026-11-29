"""Compile a reviewed source revision into an issued native catalog, offline.

The SQL is data, never a database migration. Native identities are immutable;
the explicit source bindings and source checkpoint are mandatory inputs.
"""
import argparse
from collections import Counter, defaultdict
import copy
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'ServerManager'))
from item_catalog import Catalog, GAINS
from legacy_item_migration import PROTO_FIELDS, NAME_FIELDS, decode_table, value_hash, file_hash, content_code
from legacy_equipment_rules import bonus
from convert_legacy_equipment import effects, fixed_attack, attribute_document, asset
from convert_quest_tokens import read_visuals, read_locales, translation_for, SQL_LOCALES
from convert_shop_content import costume_attributes
from read_legacy_sql import read_dump


class RevisionCatalog(Catalog):
    # Batch edits retain copy-on-write ownership checks but defer the expensive
    # unused-profile sweep until the whole revision is assembled.
    def referenced(self):return set()


def normalized(row, previous=None):
    previous = previous or {}
    result = {k: row.get(k, previous.get(k, 0)) for k in PROTO_FIELDS}
    result['locale_name'] = row.get('locale_name', row['name'])
    for field in NAME_FIELDS:
        if result[field] is None:result[field]=previous.get(field) or ''
    # The dump's HU column uses the old double-accent substitutions throughout.
    result['locale_name_hu'] = result['locale_name_hu'].translate(str.maketrans('ûõÛÕ', 'űőŰŐ'))
    return result


def entries(values):
    return [dict(bonus_id=str(k), value_scaled=str(v)) for k, v in sorted(values.items()) if v]


def rebase_document(doc):
    """Native level zero owns the base profile; later states carry deltas."""
    first=min(doc['levels'],key=lambda r:int(r['level']))
    baseline=Counter({int(b['bonus_id']):int(b['value_scaled']) for b in first['bonuses']})
    doc['bonuses']=entries(baseline)
    for level in doc['levels']:
        current=Counter({int(b['bonus_id']):int(b['value_scaled']) for b in level['bonuses']})
        level['bonuses']=entries({k:current[k]-baseline[k] for k in current.keys()|baseline.keys()})


def finalize_additions(result, source):
    model=RevisionCatalog(result['packet']);rows={r['vnum']:r for r in source['item_proto']};extras={r['vnum']:r for r in source['item_extra_proto']}
    for ref in result['additions']:
        row=rows[ref['source_id']];key=(ref['item']['category_id'],ref['item']['local_id']);doc=model.item(key)
        doc['use'].update(allowed_classes=str(15 & ~(row['antiflag']>>2)),allowed_sexes=str(3 & ~((row['antiflag']&1)<<1|(row['antiflag']&2)>>1)))
        doc['trade'].update(allow_trade=str(int(not row['antiflag']&8192)),allow_drop=str(int(not row['antiflag']&128)),allow_sell=str(int(not row['antiflag']&256)))
        birth=None
        if key[0]==4:
            profile=next(r['profile_id'] for r in result['pools'] if r['slot']=='costume_body')
            model.replace('item_attribute_binding',dict(category_id=key[0],local_id=key[1]),[dict(category_id=key[0],local_id=key[1],profile_id=profile)])
            doc.update(model.attribute_document(doc['base']))
            template=next(r for r in model.tables['item_base'] if 'king_s_armor_f_permanent' in r['content_code'])
            rules=next(r for r in model.tables['item_definition_rules'] if r['category_id']==template['category_id'] and r['local_id']==template['local_id'])
            birth=rules['birth_attribute_profile_id']
        doc['definition_rules']=[dict(category_id=str(key[0]),local_id=str(key[1]),refinement_level='0',display_refinement_offset='0',rarity=str(extras.get(row['vnum'],{}).get('rarity',0)),
            clock_kind='1',duration_ms='0',allow_account_storage=str(int(not row['antiflag']&131072)),allow_acquire=str(int(not row['antiflag']&64)),allow_unequip=str(int(not row['flag']&256)),
            allowed_empires=str(7 & ~(row['antiflag']>>9)),minimum_grant_count='1',birth_magic_chance_bp=str(min(100,row['magic_pct'])*100),birth_socket_chance_bp='0',birth_addon='0',unique_group='',
            available='1',attribute_reroll_group='1',weapon_effect_alternate='0',birth_open_stone_sockets='0',birth_attribute_profile_id=birth)]
        model.apply(doc,key,encode_result=False)
    result['packet']['tables']=model.encode()
    return result


def source_bonuses(row, extra):
    row=dict(row)
    for i in range(5):
        # APPLY94 targets the absent fifth class. Hair can still retain its
        # supported bonuses; this inactive source field is audited separately.
        if row['applytype'+str(i)]==94:row['applytype'+str(i)]=0
    result = effects(row)
    for i in range(2):
        if extra.get('bonus_type'+str(i)):
            b = bonus(extra['bonus_type'+str(i)], extra['bonus_value'+str(i)])
            result[int(b['bonus_id'])] += int(b['value_scaled'])
    return result


def validate_changed_policy(row, previous):
    """Reject active fields this revision path cannot faithfully update."""
    changed={k for k in PROTO_FIELDS-set(NAME_FIELDS) if row[k]!=previous[k]}
    handled={'gold','shop_buy_price','refined_vnum','refine_set','immuneflag'}
    handled.update(f'apply{kind}{i}' for kind in ('type','value') for i in range(5))
    for i in range(2):
        if row[f'limittype{i}']==previous[f'limittype{i}']==1:handled.add(f'limitvalue{i}')
    if row['type']==1:handled.update('value'+str(i) for i in range(1,6))
    if row['type']==2 and row['subtype'] in (0,1,2,4):handled.update(('value1','value5'))
    if row['type']==28 and row['subtype']==2:handled.add('value5')
    if changed-handled:raise ValueError('changed_source_policy_requires_review:'+str(row['vnum'])+':'+','.join(sorted(changed-handled)))


def compile_revision(packet, source, old, bindings, project):
    model = RevisionCatalog(copy.deepcopy(packet))
    originally_referenced=Catalog.referenced(model)
    source=copy.deepcopy(source)
    # User-reviewed duplicate policy: retain the first authored rows. Fail if
    # a future dump introduces another ambiguity; never silently use SQL order.
    review=json.loads((Path(__file__).resolve().parents[3]/'config/item_combat/razi_source_revision.json').read_text(encoding='utf8'))
    approved={r['apply']:r for r in review['attribute_duplicates']}
    seen={};duplicates=[];effective=[]
    for row in source['item_attr']:
        if row['apply'] in seen:
            decision=approved.get(row['apply'])
            if not decision or value_hash(row)!=decision['discarded_sha256'] or value_hash(seen[row['apply']])!=decision['retained_sha256']:raise ValueError('unreviewed_attribute_duplicate')
            duplicates.append(row);continue
        seen[row['apply']]=row;effective.append(row)
    source['item_attr']=effective
    before_keys = {(int(r['category_id']), int(r['local_id'])): r['content_code'] for r in model.tables['item_base']}
    by_id = {r['vnum']: normalized(r, old.get(r['vnum'])) for r in source['item_proto']}
    for identity,row in by_id.items():
        if identity in old:validate_changed_policy(row,old[identity])
    extras = {r['vnum']: r for r in source['item_extra_proto']}
    refs = {r['source_id']: copy.deepcopy(r) for r in bindings}
    # These non-equipment seals have one native state. Their internal old names
    # contain '+9', which never represented a native refinement state.
    for ref in refs.values():
        key = (ref['item']['category_id'], ref['item']['local_id'])
        if before_keys.get(key) != ref['content_code']:
            raise ValueError('issued_binding_changed:'+str(ref['source_id']))
        if ref['source_id'] not in old or value_hash(old[ref['source_id']]) != ref['source_row_hash']:
            raise ValueError('source_checkpoint_changed:'+str(ref['source_id']))
    refs[611528] = dict(source_id=611528, item=dict(category_id=15, local_id=564),
                        refinement_level=0, content_code='companion.kalapos_nyul', source_row_hash=value_hash(old[611528]))
    visuals = read_visuals(project / 'Assets/Metin2/GeneratedData/Metin2ItemCatalog.asset')
    locales, _ = read_locales(project)
    translations = {}; assets = {}; changed = []; inactive = []; additions = []
    gameplay = PROTO_FIELDS - set(NAME_FIELDS) - {'vnum_range'}
    affected = {n for n, r in by_id.items() if n in old and any(r[k] != old[n][k] for k in gameplay)} | set(extras)
    grouped = defaultdict(list)
    for identity in sorted(affected):
        if identity not in refs:
            if identity in (74549,74554,74559):
                inactive.append(dict(source_id=identity, reason='retired_fifth_class_hair'))
                continue
            if identity in (49119,49120):continue  # recovered below
            raise ValueError('unmapped_changed_source:'+str(identity))
        ref=refs[identity];key=(ref['item']['category_id'],ref['item']['local_id'])
        grouped[key].append(identity)
        for i in range(5):
            if by_id[identity]['applytype'+str(i)]==94:
                inactive.append(dict(source_id=identity,reason='unsupported_fifth_class_bonus',field='applytype'+str(i),value=by_id[identity]['applyvalue'+str(i)]))
    # Resolve every state of a changed issued family, including unchanged levels.
    all_states=defaultdict(dict)
    for identity, ref in refs.items():
        if identity in by_id:
            key=(ref['item']['category_id'],ref['item']['local_id'])
            level=ref['refinement_level']
            if level in all_states[key] and all_states[key][level] != identity:
                raise ValueError('ambiguous_native_state:'+str(key))
            all_states[key][level]=identity
    for key, identities in sorted(grouped.items()):
        doc=model.item(key);base=doc['base'];states=all_states[key]
        root=by_id[states[min(states)]]
        if key[0]==15 and root['type']==28 and root['subtype']==2 and root['value5']!=old[root['vnum']]['value5']:
            if root['value5'] not in (0,1):raise ValueError('unsupported_flight_flag')
            doc['child']['flying_mount']=str(root['value5'])
        # Passive quest tokens do not acquire equipment effects from stale SQL.
        if key[0] == 10:
            inactive.extend(dict(source_id=n,reason='passive_token_source_applies_are_inert') for n in identities)
            continue
        baseline=Counter({int(b['bonus_id']):int(b['value_scaled']) for b in doc['bonuses']})
        doc['bonuses']=[]
        attacks={level:fixed_attack(by_id[n]) for level,n in states.items()} if key[0]==1 else {}
        if attacks:
            # Include any native states absent from the old source bindings.
            for level in doc['levels']:
                lv=int(level['level'])
                attacks.setdefault(lv,tuple(int(doc['child'][field])+int(level[gain]) for field,gain in
                    [('physical_attack_base_raw','physical_attack_gain_raw'),('magical_attack_base_raw','magical_attack_gain_raw')]))
            minima=tuple(min(v[i] for v in attacks.values()) for i in range(2))
            doc['child'].update(physical_attack_base_raw=str(minima[0]),magical_attack_base_raw=str(minima[1]))
        for level in doc['levels']:
            lv=int(level['level']);identity=states.get(lv)
            if identity is None:
                resolved=baseline.copy();resolved.update({int(b['bonus_id']):int(b['value_scaled']) for b in level['bonuses']})
            else:
                row=by_id[identity];resolved=source_bonuses(row,extras.get(identity,{}))
                level.update(minimum_level=str(max((row['limitvalue'+str(i)] for i in range(2) if row['limittype'+str(i)]==1),default=0)),
                             buy_amount=str(row['gold']),sell_amount=str(row['shop_buy_price']))
            level['bonuses']=entries(resolved)
            if attacks:
                level.update(physical_attack_gain_raw=str(attacks[lv][0]-minima[0]),magical_attack_gain_raw=str(attacks[lv][1]-minima[1]))
        rebase_document(doc)
        base['min_level']=str(min(int(r.get('minimum_level') or base['min_level']) for r in doc['levels']))
        model.apply(doc,key,encode_result=False)
        changed.append(dict(item=dict(category_id=key[0],local_id=key[1]),content_code=base['content_code'],source_ids=identities))
        if len(changed)%100==0:print('Updated native definitions:',len(changed),flush=True)
    # Apply current source pools to all ordinary issued equipment. Keep old
    # candidate identities at zero weight, so already-owned rolls remain legal.
    profiles={};pool_audit=[]
    for key, states in sorted(all_states.items()):
        row=by_id[next(iter(states.values()))]
        if key[0] not in (1,2,3) or row['type'] not in (1,2) or row['type']==2 and row['subtype']>6:continue
        slot='weapon' if row['type']==1 else row['subtype']
        if slot not in profiles:
            doc=model.item(key)
            new=attribute_document({'player.'+k:v for k,v in source.items()},row)
            # Admission-only candidates retain the largest previously admitted
            # slot capacities, independently of the new roll probabilities.
            old_profiles=[]
            for binding in model.tables['item_attribute_binding']:
                bkey=(int(binding['category_id']),int(binding['local_id']))
                if bkey[0]==key[0]:old_profiles.append(binding['profile_id'])
            existing={(r['pool_kind'],r['bonus_id']) for r in new['attribute_candidates']}
            for c in model.tables['attribute_candidate']:
                pair=(c['pool_kind'],c['bonus_id'])
                if c['profile_id'] not in old_profiles or pair in existing:continue
                # Restrict compatibility to the same source slot, not every
                # other item in a broad native category.
                original=doc['attribute_candidates']
                if not any((r['pool_kind'],r['bonus_id'])==pair for r in original):continue
                existing.add(pair);new['attribute_candidates'].append(dict(pool_kind=pair[0],bonus_id=pair[1],weight='0'))
                v=next(r for r in model.tables['attribute_value'] if r['profile_id']==c['profile_id'] and (r['pool_kind'],r['bonus_id'])==pair)
                new['attribute_values'].append(dict(pool_kind=pair[0],bonus_id=pair[1],tier='1',value_scaled=v['value_scaled']))
                if not any(g['pool_kind']==pair[0] for g in new['attribute_groups']):new['attribute_groups'].append(dict(pool_kind=pair[0],capacity={'1':'5','2':'2','3':'1'}[pair[0]],exclude_static='1' if pair[0]=='1' else '0'))
            doc.update(new);model.apply_attributes(doc,key)
            profiles[slot]=next(r['profile_id'] for r in model.tables['item_attribute_binding'] if (int(r['category_id']),int(r['local_id']))==key)
            pool_audit.append(dict(slot=slot,profile_id=profiles[slot],candidates=len(new['attribute_candidates'])))
        else:model.replace('item_attribute_binding',dict(category_id=key[0],local_id=key[1]),[dict(category_id=key[0],local_id=key[1],profile_id=profiles[slot])])
    for key, states in sorted(all_states.items()):
        row=by_id[next(iter(states.values()))]
        if key[0]!=4 or row['type']!=28 or row['subtype'] not in (0,1,6):continue
        slot={0:'costume_body',1:'costume_hair',6:'costume_weapon'}[row['subtype']]
        if slot not in profiles:
            doc=model.item(key);new=costume_attributes({'player.item_attr':source['item_attr']},slot)
            existing={(r['pool_kind'],r['bonus_id']) for r in new['attribute_candidates']}
            for row in doc['attribute_candidates']:
                pair=(row['pool_kind'],row['bonus_id'])
                if pair in existing:continue
                existing.add(pair);new['attribute_candidates'].append(dict(row,weight='0'))
                new['attribute_values'].extend(r for r in doc['attribute_values'] if (r['pool_kind'],r['bonus_id'])==pair)
                if not any(g['pool_kind']==pair[0] for g in new['attribute_groups']):new['attribute_groups'].extend(g for g in doc['attribute_groups'] if g['pool_kind']==pair[0])
            doc.update(new);model.apply_attributes(doc,key)
            profiles[slot]=next(r['profile_id'] for r in model.tables['item_attribute_binding'] if (int(r['category_id']),int(r['local_id']))==key)
            pool_audit.append(dict(slot=slot,profile_id=profiles[slot],candidates=len(new['attribute_candidates'])))
        else:model.replace('item_attribute_binding',dict(category_id=key[0],local_id=key[1]),[dict(category_id=key[0],local_id=key[1],profile_id=profiles[slot])])
    def new_item(row, category, icon, icon_proof):
        doc=model.new(category);base=doc['base'];code=content_code(row,category,set(before_keys.values())|set(translations))
        base.update(content_code=code,name_key='item.'+code+'.name',description_key='item.'+code+'.description',icon_asset=icon,
                    inventory_height=str(row['size']),buy_amount=str(row['gold']),sell_amount=str(row['shop_buy_price']))
        translations[code]=translation_for(row,code,locales);assets[code]=dict(icon=icon_proof,equipment=[])
        return doc
    def finish(row,doc):
        model.apply(doc,encode_result=False);category=int(doc['base']['category_id']);local=int(doc['base']['local_id'])
        model.packet['sequences'][str(category)]=str(local+1)
        ref=dict(source_id=row['vnum'],item=dict(category_id=category,local_id=local),refinement_level=0,content_code=doc['base']['content_code'],source_row_hash=value_hash(row))
        refs[row['vnum']]=ref;additions.append(ref)
    # Explicit visual reuse: the source dump contains no new juice artwork.
    # These are the corresponding authored herbalism drink icons, not inferred
    # runtime vnum fallbacks. The proof remains in the release evidence.
    icon_numbers=list(range(50801,50805))+list(range(50813,50821))
    for n in range(620000,620012):
        row=by_id[n];alias=icon_numbers[n-620000];icon=f'season1/icon/item/{alias}.tga'
        path='Assets/Metin2/Generated/ItemIcons/'+icon
        if not (project/path).is_file():raise ValueError('missing_juice_icon:'+path)
        doc=new_item(row,5,icon,dict(asset(project,path),source_visual_alias=alias))
        doc['base']['max_stack']='1';doc.update(Catalog.toggle_defaults(doc['base']['local_id']));doc['recovery']=doc['effect']=None
        doc['toggle'].update(duration_ms=str(row['limitvalue0']*1000),allowed_contexts='15',allow_during_pvp='1')
        doc['toggle_group']['code']='catalog.toggle_group_'+str(row['value0']);doc['toggle_bonuses']=[bonus(row['applytype0'],row['applyvalue0'])]
        finish(row,doc)
    for n in range(650000,650025):
        row=by_id[n];path=f'Assets/Metin2/Resources/Metin2/WarriorExpansion/Books/{n}.png'
        doc=new_item(row,9,f'Metin2/WarriorExpansion/Books/{n}.png',asset(project,path));doc['book_targets'][0]['skill_id']=str(row['value0'])
        for step in doc['book_steps']:
            step.update(required_successes=str(int(step['current_level'])-18),delay_minimum_ms='64800000',delay_maximum_ms='64800000')
        finish(row,doc)
    # Recovered permanent royal costumes: model assets exist for all four jobs.
    # Their source icons are missing, so use the authored royal costume icon.
    for n in (49119,49120):
        royal_icon='icon/item/049117.tga' if n==49119 else 'icon/item/049118.tga'
        row=by_id[n];doc=new_item(row,4,royal_icon,dict(asset(project,'Assets/Metin2/Generated/ItemIcons/'+royal_icon),visual_reuse='royal_costume'))
        doc['use']['allowed_sexes']='2' if n==49119 else '1'
        doc['visuals']=[];races=((0,4),(5,1),(2,6),(7,3))
        for c in range(4):
            sex=1 if n==49119 else 0;race=races[c][sex];path=f'Assets/Metin2/AddressableContent/Equipment/a{race}_40019.asset'
            assets[doc['base']['content_code']]['equipment'].append(asset(project,path))
            doc['visuals'].append(dict(character_class=str(c+1),sex=str(sex+1),model_asset=f'Metin2Equipment/a{race}_40019'))
        doc['bonuses']=entries(source_bonuses(row,extras.get(n,{})));finish(row,doc)
    recipes={r['id']:r for r in source['refine_proto']};edges=[]
    for identity,row in sorted(by_id.items()):
        if identity not in old or row['refined_vnum']==old[identity]['refined_vnum']:continue
        if not row['refined_vnum']:raise ValueError('removed_refinement_requires_review')
        a=refs[identity];b=refs[row['refined_vnum']];key=(a['item']['category_id'],a['item']['local_id']);doc=model.item(key)
        recipe=recipes[row['refine_set']];ingredients=[]
        for i in range(5):
            if recipe['count'+str(i)]:
                ref=refs[recipe['vnum'+str(i)]];ingredients.append(dict(category_id=str(ref['item']['category_id']),local_id=str(ref['item']['local_id']),refinement_level=str(ref['refinement_level']),amount=str(recipe['count'+str(i)])))
        if any(int(r['source_level'])==a['refinement_level'] for r in doc['recipes']):raise ValueError('conflicting_source_recipe')
        doc['recipes'].append(dict(recipe_id=None,code='razi.transform_'+str(identity),source_level=str(a['refinement_level']),target_category_id=str(b['item']['category_id']),target_local_id=str(b['item']['local_id']),target_level=str(b['refinement_level']),gold_cost=str(recipe['cost']),success_chance_bp=str(recipe['prob']*100),failure_kind='1',failure_level=None,ingredients=ingredients))
        model.apply_recipes(doc,key,True);edges.append(dict(source_id=identity,target_id=row['refined_vnum'],item=key))
    # Names change independently of statistics; never derive identities from the
    # new translated text. Strip only the reviewed native refinement suffix.
    for key, states in all_states.items():
        identity=states[min(states)];row=by_id[identity];code=before_keys[key]
        changed_languages={language for language,column in SQL_LOCALES.items() if row[column]!=old[identity][column]}
        if changed_languages:
            translated=translation_for(row,code,locales)
            translated['texts']={language:text for language,text in translated['texts'].items() if language in changed_languages}
            if key[0] in (1,2,3,7):
                for text in translated['texts'].values():text['name']=re.sub(r'\s*(?:\+|x)\s*[0-9]+\s*$','',text['name']).strip()
            translations[code]=translated
    # Rarity is a per-refinement definition rule, not an item instance roll.
    for key, states in all_states.items():
        for level,identity in states.items():
            extra=extras.get(identity)
            if extra:
                rule=next((r for r in model.tables['item_definition_rules'] if (int(r['category_id']),int(r['local_id']),int(r['refinement_level']))==(*key,level)),None)
                if rule:rule['rarity']=str(extra['rarity'])
    model.prune(originally_referenced-Catalog.referenced(model))
    result=dict(packet,tables=model.encode(),sequences=model.packet['sequences'])
    result.pop('hash',None)
    if any(next(r['content_code'] for r in model.tables['item_base'] if (int(r['category_id']),int(r['local_id']))==key)!=code for key,code in before_keys.items()):raise ValueError('issued_identity_changed')
    return dict(packet=result,changed=changed,additions=additions,inactive=inactive,pools=pool_audit,refinement_edges=edges,
                localization=translations,assets=assets,bindings=sorted(refs.values(),key=lambda r:r['source_id']),duplicate_rows_skipped=duplicates,
                source_rows=len(source['item_proto']),before_items=len(before_keys),after_items=len(model.tables['item_base']))


def main():
    p=argparse.ArgumentParser();p.add_argument('--dump',type=Path,required=True);p.add_argument('--checkpoint',type=Path,required=True);p.add_argument('--catalog',type=Path,required=True);p.add_argument('--bindings',type=Path,required=True);p.add_argument('--project',type=Path,required=True);p.add_argument('--helper',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    source,_=read_dump(a.dump);old={r['vnum']:r for r in decode_table(json.loads((a.checkpoint/'player.item_proto.json').read_text(encoding='utf8')))}
    refs=json.loads(a.bindings.read_text(encoding='utf8'));refs=refs['accepted'] if isinstance(refs,dict) else refs
    result=finalize_additions(compile_revision(json.loads(a.catalog.read_text(encoding='utf8')),source,old,refs,a.project),source)
    from retire_unreachable_talismans import apply_policy
    result['packet'],result['talisman_retirement']=apply_policy(result['packet'],source=source)
    import item_catalog
    blank=item_catalog.blank(a.helper)
    result['packet']['tables']['bonus_definition']=blank['tables']['bonus_definition']
    result['packet']['bonuses']=blank['bonuses']
    result['packet']['hash']=item_catalog.run_tool(dict(action='validate',tables=result['packet']['tables']),executable=a.helper)['hash']
    result.update(dump_sha256=file_hash(a.dump),preserved_hash=json.loads(a.catalog.read_text(encoding='utf8'))['hash'])
    a.output.write_text(json.dumps(result,ensure_ascii=False,separators=(',',':'))+'\n',encoding='utf8')
    print(json.dumps({k:len(v) if isinstance(v,list) else v for k,v in result.items() if k in ('changed','additions','inactive','pools','refinement_edges','source_rows','before_items','after_items')},ensure_ascii=False))


if __name__=='__main__':main()
