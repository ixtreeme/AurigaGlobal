"""Audited OFFLINE source decoder. Source APPLY IDs never enter runtime data.

The native identities below are stable, named character properties. Percent
properties retain percentage POINT contributions (including proc chances),
not a superficially similar continuous damage multiplier.
"""
# native ID, source APPLY, native name, point symbol, unit, Hungarian label
EFFECTS = [
 (35,1,'MaximumHpFlat','POINT_MAX_HP','Raw','Maximális életerő'),
 (36,2,'MaximumSpFlat','POINT_MAX_SP','Raw','Maximális energia'),
 (37,7,'AttackSpeedFlat','POINT_ATT_SPEED','Integer','Támadási sebesség'),
 (38,8,'MovementSpeedFlat','POINT_MOV_SPEED','Integer','Mozgási sebesség'),
 (39,9,'CastSpeedFlat','POINT_CASTING_SPEED','Integer','Varázslási sebesség'),
 (40,10,'HpRegeneration','POINT_HP_REGEN','BasisPoints','Életerő-regeneráció'),
 (41,11,'SpRegeneration','POINT_SP_REGEN','BasisPoints','Energiaregeneráció'),
 (42,12,'PoisonChance','POINT_POISON_PCT','BasisPoints','Mérgezési esély'),
 (43,13,'StunChance','POINT_STUN_PCT','BasisPoints','Ájulási esély'),
 (44,14,'SlowChance','POINT_SLOW_PCT','BasisPoints','Lassítási esély'),
 (45,15,'CriticalProcChance','POINT_CRITICAL_PCT','BasisPoints','Kritikus találat esélye'),
 (46,16,'PiercingProcChance','POINT_PENETRATE_PCT','BasisPoints','Átható találat esélye'),
 (47,17,'HumanDamage','POINT_ATTBONUS_HUMAN','BasisPoints','Emberek elleni erő'),
 (48,18,'AnimalDamage','POINT_ATTBONUS_ANIMAL','BasisPoints','Állatok elleni erő'),
 (49,19,'OrcDamage','POINT_ATTBONUS_ORC','BasisPoints','Orkok elleni erő'),
 (50,20,'MysticDamage','POINT_ATTBONUS_MILGYO','BasisPoints','Ezoterikusok elleni erő'),
 (51,21,'UndeadDamage','POINT_ATTBONUS_UNDEAD','BasisPoints','Élőholtak elleni erő'),
 (52,22,'DevilDamage','POINT_ATTBONUS_DEVIL','BasisPoints','Ördögök elleni erő'),
 (53,23,'HpAbsorption','POINT_STEAL_HP','BasisPoints','Életerő-elszívás'),
 (54,24,'SpAbsorption','POINT_STEAL_SP','BasisPoints','Energiaelszívás'),
 (55,25,'SpBurnChance','POINT_MANA_BURN_PCT','BasisPoints','Energiarombolási esély'),
 (56,26,'SpRecoveryOnDamage','POINT_DAMAGE_SP_RECOVER','BasisPoints','Energia-visszatöltés találatkor'),
 (57,27,'MeleeBlockChance','POINT_BLOCK','BasisPoints','Közelharci kivédés esélye'),
 (58,28,'ArrowDodgeChance','POINT_DODGE','BasisPoints','Nyílelkerülés esélye'),
 (59,29,'SwordResistance','POINT_RESIST_SWORD','BasisPoints','Kardellenállás'),
 (60,30,'TwoHandedResistance','POINT_RESIST_TWOHAND','BasisPoints','Kétkezes ellenállás'),
 (61,31,'DaggerResistance','POINT_RESIST_DAGGER','BasisPoints','Tőrellenállás'),
 (62,32,'BellResistance','POINT_RESIST_BELL','BasisPoints','Harangellenállás'),
 (63,33,'FanResistance','POINT_RESIST_FAN','BasisPoints','Legyezőellenállás'),
 (64,34,'ArrowResistance','POINT_RESIST_BOW','BasisPoints','Nyílellenállás'),
 (65,35,'FireResistance','POINT_RESIST_FIRE','BasisPoints','Tűzellenállás'),
 (66,36,'LightningResistance','POINT_RESIST_ELEC','BasisPoints','Villámellenállás'),
 (67,37,'MagicResistance','POINT_RESIST_MAGIC','BasisPoints','Mágiaellenállás'),
 (68,38,'WindResistance','POINT_RESIST_WIND','BasisPoints','Szélellenállás'),
 (69,39,'MeleeReflection','POINT_REFLECT_MELEE','BasisPoints','Közelharci visszaverés'),
 (70,40,'CurseReflection','POINT_REFLECT_CURSE','BasisPoints','Átokvisszaverés'),
 (71,41,'PoisonResistance','POINT_POISON_REDUCE','BasisPoints','Mérgezésellenállás'),
 (72,42,'SpRecoveryOnKill','POINT_KILL_SP_RECOVER','BasisPoints','Energia-visszatöltés öléskor'),
 (73,43,'ExperienceDoubleChance','POINT_EXP_DOUBLE_BONUS','BasisPoints','Dupla tapasztalat esélye'),
 (74,44,'GoldDoubleChance','POINT_GOLD_DOUBLE_BONUS','BasisPoints','Dupla pénz esélye'),
 (75,45,'ItemDropChance','POINT_ITEM_DROP_BONUS','BasisPoints','Tárgyszerzési bónusz'),
 (76,46,'PotionEfficiency','POINT_POTION_BONUS','BasisPoints','Italhatékonyság'),
 (77,47,'HpRecoveryOnKill','POINT_KILL_HP_RECOVERY','BasisPoints','Életerő-visszatöltés öléskor'),
 (78,48,'StunImmunity','POINT_IMMUNE_STUN','Integer','Ájulás elleni immunitás'),
 (79,49,'SlowImmunity','POINT_IMMUNE_SLOW','Integer','Lassítás elleni immunitás'),
 (80,50,'FallImmunity','POINT_IMMUNE_FALL','Integer','Fellökés elleni immunitás'),
 (81,52,'BowDistance','POINT_BOW_DISTANCE','Integer','Íj hatótávolsága'),
 (82,53,'PhysicalAttackGradeBonus','POINT_ATT_GRADE_BONUS','Raw','Fizikai támadóérték'),
 (83,54,'PhysicalDefenseGradeBonus','POINT_DEF_GRADE_BONUS','Raw','Fizikai védőérték'),
 (84,55,'MagicalAttackGradeBonus','POINT_MAGIC_ATT_GRADE_BONUS','Raw','Mágikus támadóérték'),
 (85,56,'MagicalDefenseGradeBonus','POINT_MAGIC_DEF_GRADE_BONUS','Raw','Mágikus védőérték'),
 (86,57,'CurseChance','POINT_CURSE_PCT','BasisPoints','Átok esélye'),
 (87,59,'WarriorDamage','POINT_ATTBONUS_WARRIOR','BasisPoints','Harcosok elleni erő'),
 (88,60,'AssassinDamage','POINT_ATTBONUS_ASSASSIN','BasisPoints','Nindzsák elleni erő'),
 (89,61,'SuraDamage','POINT_ATTBONUS_SURA','BasisPoints','Surák elleni erő'),
 (90,62,'ShamanDamage','POINT_ATTBONUS_SHAMAN','BasisPoints','Sámánok elleni erő'),
 (91,63,'MonsterDamage','POINT_ATTBONUS_MONSTER','BasisPoints','Szörnyek elleni erő'),
 (92,64,'AttackMultiplier','POINT_ATT_BONUS','BasisPoints','Támadási bónusz'),
 (93,65,'PremiumDefense','POINT_MALL_DEFBONUS','BasisPoints','Prémium védelem'),
 (94,66,'PremiumExperience','POINT_MALL_EXPBONUS','BasisPoints','Prémium tapasztalat'),
 (95,67,'PremiumItemDrop','POINT_MALL_ITEMBONUS','BasisPoints','Prémium tárgyszerzés'),
 (96,68,'PremiumGold','POINT_MALL_GOLDBONUS','BasisPoints','Prémium pénzszerzés'),
 (97,69,'MaximumHpPercent','POINT_MAX_HP_PCT','BasisPoints','Maximális életerő százalék'),
 (98,70,'MaximumSpPercent','POINT_MAX_SP_PCT','BasisPoints','Maximális energia százalék'),
 (99,71,'SkillDamagePercent','POINT_SKILL_DAMAGE_BONUS','BasisPoints','Képességsebzés'),
 (100,72,'NormalDamagePercent','POINT_NORMAL_HIT_DAMAGE_BONUS','BasisPoints','Átlagos sebzés'),
 (101,73,'SkillDefensePercent','POINT_SKILL_DEFEND_BONUS','BasisPoints','Képességvédelem'),
 (102,74,'NormalDefensePercent','POINT_NORMAL_HIT_DEFEND_BONUS','BasisPoints','Átlagos sebzés elleni védelem'),
 (103,75,'EventExperience','POINT_PC_BANG_EXP_BONUS','BasisPoints','Esemény-tapasztalat'),
 (104,76,'EventItemDrop','POINT_PC_BANG_DROP_BONUS','BasisPoints','Esemény-tárgyszerzés'),
 (105,78,'WarriorResistance','POINT_RESIST_WARRIOR','BasisPoints','Harcosellenállás'),
 (106,79,'AssassinResistance','POINT_RESIST_ASSASSIN','BasisPoints','Nindzsaellenállás'),
 (107,80,'SuraResistance','POINT_RESIST_SURA','BasisPoints','Suraellenállás'),
 (108,81,'ShamanResistance','POINT_RESIST_SHAMAN','BasisPoints','Sámánellenállás'),
 (109,85,'MagicAttackMultiplier','POINT_MAGIC_ATT_BONUS_PER','BasisPoints','Mágikus támadás százalék'),
 (110,86,'MeleeMagicAttackMultiplier','POINT_MELEE_MAGIC_ATT_BONUS_PER','BasisPoints','Közelharci és mágikus támadás'),
 (111,87,'IceResistance','POINT_RESIST_ICE','BasisPoints','Jégellenállás'),
 (112,88,'EarthResistance','POINT_RESIST_EARTH','BasisPoints','Földellenállás'),
 (113,89,'DarkResistance','POINT_RESIST_DARK','BasisPoints','Sötétségellenállás'),
 (114,90,'CriticalProcResistance','POINT_RESIST_CRITICAL','BasisPoints','Kritikus találat elleni védelem'),
 (115,91,'PiercingProcResistance','POINT_RESIST_PENETRATE','BasisPoints','Átható találat elleni védelem'),
 (117,97,'SwordDefenseReduction','POINT_ATTBONUS_IRR_SPADA','BasisPoints','Kardellenállás csökkentése'),
 (118,98,'TwoHandedDefenseReduction','POINT_ATTBONUS_IRR_SPADONE','BasisPoints','Kétkezes ellenállás csökkentése'),
 (119,99,'DaggerDefenseReduction','POINT_ATTBONUS_IRR_PUGNALE','BasisPoints','Tőrellenállás csökkentése'),
 (120,100,'ArrowDefenseReduction','POINT_ATTBONUS_IRR_FRECCIA','BasisPoints','Nyílellenállás csökkentése'),
 (121,101,'FanDefenseReduction','POINT_ATTBONUS_IRR_VENTAGLIO','BasisPoints','Legyezőellenállás csökkentése'),
 (122,102,'BellDefenseReduction','POINT_ATTBONUS_IRR_CAMPANA','BasisPoints','Harangellenállás csökkentése'),
 (123,103,'HumanResistance','POINT_RESIST_MEZZIUOMINI','BasisPoints','Emberek elleni ellenállás'),
 (124,104,'TalismanDefense','POINT_DEF_TALISMAN','Integer','Talizmánvédelem'),
 (125,105,'InsectDamage','POINT_ATTBONUS_INSECT','BasisPoints','Rovarok elleni erő'),
 (126,106,'DesertDamage','POINT_ATTBONUS_DESERT','BasisPoints','Sivatagi szörnyek elleni erő'),
 (127,107,'ZodiacDamage','POINT_ATTBONUS_FORT_ZODIAC','BasisPoints','Zodiákus elleni erő'),
 (128,108,'LightningDamage','POINT_ATTBONUS_ELEC','BasisPoints','Villámerő'),
 (129,109,'FireDamage','POINT_ATTBONUS_FIRE','BasisPoints','Tűzerő'),
 (130,110,'IceDamage','POINT_ATTBONUS_ICE','BasisPoints','Jégerő'),
 (131,111,'WindDamage','POINT_ATTBONUS_WIND','BasisPoints','Szélerő'),
 (132,112,'EarthDamage','POINT_ATTBONUS_EARTH','BasisPoints','Földerő'),
 (133,113,'DarkDamage','POINT_ATTBONUS_DARK','BasisPoints','Sötétség ereje'),
 (134,115,'MagicResistanceReduction','POINT_RESIST_MAGIC_REDUCTION','BasisPoints','Mágiaellenállás csökkentése'),
 (135,116,'StoneDamage','POINT_ATTBONUS_METIN','BasisPoints','Metinkövek elleni erő'),
 (136,117,'BossDamage','POINT_ATTBONUS_BOSS','BasisPoints','Főnökök elleni erő'),
 (137,118,'MonsterResistance','POINT_RESIST_MONSTER','BasisPoints','Szörnyellenállás'),
 (138,119,'NormalMonsterDamage','POINT_ATTBONUS_MEDI_PVM','BasisPoints','Átlagos sebzés szörnyek ellen'),
 (139,120,'MonsterCriticalChance','POINT_PVM_CRITICAL_PCT','BasisPoints','Kritikus esély szörnyek ellen'),
 (140,121,'RuneMonsterDamage','POINT_RUNE_MONSTERS','BasisPoints','Rúnaszörnyek elleni erő'),
 (141,122,'DoubleItemDrop','POINT_DOUBLE_DROP_ITEM','BasisPoints','Dupla tárgyszerzés'),
 (142,123,'WeaponDefensePiercing','POINT_IRR_WEAPON_DEFENSE','BasisPoints','Fegyvervédelem áthatolása'),
 (143,58,'MaximumStaminaFlat','POINT_MAX_STAMINA','Raw','Maximális állóképesség'),
]
# Direct point effects are independent of the source APPLY table. In particular
# APPLY64 really maps to POINT_ATT_BONUS, while these consumables directly use
# the separate capped premium attack point.
DIRECT_POINTS = [(144,'PremiumAttack','POINT_MALL_ATTBONUS','BasisPoints','Prémium támadás (legfeljebb +300 sebzés)')]
PROPERTIES = [(116,'ArmorPhysicalDefense','Raw','Felszerelés fizikai védelme'),
              (177,'AllAttributes','Integer','Összes alapérték')]
APPLY = {source:(identity,{'Raw':1000,'BasisPoints':100,'Integer':1}[unit]) for identity,source,_,_,unit,_ in EFFECTS}
APPLY.update({3:(31,1),4:(32,1),5:(29,1),6:(30,1)})
APPLY_NAMES={point.removeprefix('POINT_'):source for _,source,_,point,_,_ in EFFECTS}
APPLY_NAMES.update(CON=3,INT=4,STR=5,DEX=6,CAST_SPEED=9,ATT_BONUS_TO_MONSTER=63,ATTBONUS_RUNE=121)
APPLY_NAMES.update(ATT_BONUS_TO_WARRIOR=59,ATT_BONUS_TO_ASSASSIN=60,ATT_BONUS_TO_SURA=61,ATT_BONUS_TO_SHAMAN=62)


def bonus(source,value):
    from decimal import Decimal
    amount=Decimal(str(value))
    if not amount.is_finite():raise ValueError('non_finite_source_bonus')
    if source==0 and amount==0:return None
    if source not in APPLY:raise ValueError('unported_apply:'+str(source))
    identity,scale=APPLY[source]
    scaled=amount*scale
    if scaled!=scaled.to_integral_value():
        precise=precision_definitions().get(identity)
        if precise is None:raise ValueError('source_bonus_precision_requires_native_definition:'+str(source))
        identity=precise['id'];scaled=amount*1000
    if scaled!=scaled.to_integral_value():raise ValueError('source_bonus_exceeds_three_decimals')
    return dict(bonus_id=str(identity),value_scaled=str(int(scaled)))


def bonus_tiers(source,values):
    """One candidate identity and one unit for every tier in a roll pool."""
    from decimal import Decimal
    values=list(values);entries=[bonus(source,value) for value in values]
    if len({e['bonus_id'] for e in entries if e})<=1:return entries
    base=APPLY[source][0];precise=precision_definitions().get(base)
    if precise is None:raise ValueError('mixed_bonus_tier_units')
    return [dict(bonus_id=str(precise['id']),value_scaled=str(int(Decimal(str(value))*1000))) for value in values]


from functools import lru_cache
@lru_cache(maxsize=1)
def precision_definitions():
    import json
    from pathlib import Path
    path=Path(__file__).resolve().parents[3]/'config/item_combat/bonus_registry.json'
    return {r['precision_base']:r for r in json.loads(path.read_text(encoding='utf-8'))['bonuses'] if 'precision_base' in r}
