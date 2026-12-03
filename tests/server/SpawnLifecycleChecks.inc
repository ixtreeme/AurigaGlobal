// Included by the native map CLI after its fixture helpers. This exercises the
// real JSON loader, mob factory, death/destruction and ECS pulse dispatcher.
int RunSpawnLifecycleChecks(const std::string& fixtureRoot) {
    int checks = 0;
    auto Check = [&](bool value, const char* message) { ++checks; Require(value, message); };
    Require(g_registry.storage<entt::entity>().size() == 0, "spawn fixture requires an unstarted world");
    test_server = false; passes_per_sec = 25;
    PulseFixture pulse;
    LZOManager compression; ecs::MapWorld maps;
    // Real mob-party teardown emits a DB notification. Keep its connector
    // explicitly disconnected: DBPacket follows its normal early-return path.
    CLIENT_DESC offlineDatabase;
    struct DatabaseSlot { LPCLIENT_DESC previous; ~DatabaseSlot() { db_clientdesc = previous; } } databaseSlot{db_clientdesc};
    db_clientdesc = &offlineDatabase;
    CPartyManager parties;
    quest::CQuestManager quests; CMobManager mobs; CDungeonManager dungeons;
    // Character teardown uses these managers, including while a check unwinds.
    CHARACTER_MANAGER characters;
    const auto root = std::filesystem::absolute(fixtureRoot);
    PrepareMaps(root, maps);
    std::ofstream(root / "group.json") << R"({"groups":[{"name":"spawn-pair","vnum":62001,"leader":{"vnum":65001},"members":[{"vnum":65002}]}]})";
    std::ofstream(root / "group_group.json") << R"({"groups":[{"name":"spawn-choice","vnum":62002,"members":[{"vnum":62001,"prob":1}]}]})";
    Check(LocaleService_InitFlat(root.string(), "utf8mb4"), "spawn fixture locale failed");
    TMobTable tables[2]{};
    for (int i = 0; i < 2; ++i) {
        tables[i].dwVnum = 65001 + i; tables[i].bType = CHAR_TYPE_MONSTER;
        tables[i].bLevel = 1; tables[i].dwMaxHP = 100;
        tables[i].sMovingSpeed = 100; tables[i].sAttackSpeed = 100;
        tables[i].wAttackRange = 150;
        strlcpy(tables[i].szName, i ? "spawn-zero" : "spawn-cycle", sizeof(tables[i].szName));
    }
    Check(mobs.Initialize(tables, 2), "spawn fixture mob catalog failed");
    auto& spawns = maps.SpawnRuntime();
    auto Actors = [&](int32_t mapIndex, uint32_t vnum) {
        std::vector<entt::entity> result;
        for (auto actor : g_registry.view<ecs::MobDataRef, ecs::MapIndex>())
            if (ecs::PlayerRuntime::GetMapIndex(actor) == mapIndex && ecs::PlayerRuntime::GetRaceNum(actor) == vnum)
                result.push_back(actor);
        return result;
    };
    auto Destroy = [&](int32_t mapIndex, uint32_t vnum) {
        for (auto actor : Actors(mapIndex, vnum)) characters.DestroyCharacter(actor);
        characters.FlushPendingDestroy();
    };
    auto Write = [&](const char* name, int seconds, int vnum = 65001) {
        const auto path = root / name;
        std::ofstream(path) << "{\"regens\":[{\"type\":\"mob\",\"x\":1,\"y\":1,\"range_x\":0,\"range_y\":0,\"z\":0,\"dir\":1,\"time\":"
            << seconds << ",\"count\":1,\"vnum\":" << vnum << "}]}";
        return path.string();
    };
    auto Advance = [&](int64_t next) {
        Check(next >= pulse.heart.pulse && next <= INT32_MAX, "spawn test pulse moved backwards/overflowed");
        pulse.heart.pulse = static_cast<int32_t>(next);
        ecs::UpdateSpawns(next);
    };
    auto Origin = [&](entt::entity actor) {
        const auto* origin = g_registry.try_get<ecs::RegenOrigin>(actor);
        Check(origin != nullptr, "recurring mob has no generation-bearing origin");
        return origin->regen;
    };
    const auto recurring = Write("spawn-recurring.json", 2);
    Check(regen_load(recurring.c_str(), 9001, 0, 0), "real global regen loader failed");
    auto initial = Actors(9001, 65001);
    Check(initial.size() == 1 && spawns.Size() == 1, "global loader did not fill exactly one population slot");
    const auto first = initial.front(); const auto handle = Origin(first);
    const auto firstVid = ecs::PlayerRuntime::GetPacketVID(first);
    Check(spawns.Read(handle)->count == 1 && spawns.Read(handle)->scheduled,
        "global spawn population/deadline missing");
    Check(ecs::PlayerRuntime::SetRegen(first, handle) && spawns.Read(handle)->count == 1,
        "repeated origin binding changed the population");
    // Use real death and delayed character disposal. Reward services are outside
    // this offline fixture; Unity covers normal combat and reward dispatch.
    SET_BIT(g_registry.get_or_emplace<ecs::CharacterRuntimeFlagsComponent>(first).instantFlag, INSTANT_FLAG_NO_REWARD);
    CombatSystem::Dead(first, entt::null, true);
    Check(g_registry.valid(first) && CombatSystem::IsDead(first) && spawns.Read(handle)->count == 1,
        "death released population before actual character disposal");
    ++pulse.heart.pulse;
    ecs::timers::Update(pulse.heart.pulse);
    ecs::character_timers::Update(pulse.heart.pulse);
    characters.FlushPendingDestroy();
    Check(!g_registry.valid(first) && spawns.Read(handle)->count == 0,
        "real death disposal did not release its population slot");
    const int64_t due = int64_t(pulse.heart.pulse) + 50;
    Check(spawns.Schedule(handle, due), "respawn deadline could not be scheduled");
    Advance(due - 1); Check(Actors(9001, 65001).empty(), "mob respawned before its deadline");
    Advance(due); auto respawned = Actors(9001, 65001);
    Check(respawned.size() == 1 && respawned.front() != first &&
        ecs::PlayerRuntime::GetPacketVID(respawned.front()) != firstVid && Origin(respawned.front()) == handle,
        "scheduled respawn did not create a fresh real character");
    Check(spawns.Read(handle)->count == 1 && spawns.Read(handle)->duePulse == due + 50,
        "respawn did not rearm the normal interval");
    const auto second = respawned.front(); characters.DestroyCharacter(second);
    Check(!g_registry.valid(second) && spawns.Read(handle)->count == 0 && ecs::SpawnNow(handle) == 1,
        "direct character destruction did not refill the population");
    Check(ecs::SpawnNow(handle) == 0 && Actors(9001, 65001).size() == 1,
        "a full recurring definition over-spawned");
    const auto direct = Actors(9001, 65001).front();
    g_registry.destroy(direct); // Exercises the component destruction signal.
    characters.DestroyCharacter(direct); // Clears stale manager indices only.
    Check(spawns.Read(handle)->count == 0 && ecs::SpawnNow(handle) == 1,
        "direct registry destruction did not release exactly one slot");
    auto rebound = Actors(9001, 65001).front();
    const auto copy = spawns.Read(handle)->definition;
    ecs::spawn::Runtime foreign;
    const auto foreignHandle = foreign.Create(copy);
    const auto staleHandle = spawns.Create(copy); spawns.Erase(staleHandle);
    Check(!ecs::PlayerRuntime::SetRegen(rebound, foreignHandle) &&
        !ecs::PlayerRuntime::SetRegen(rebound, staleHandle) && Origin(rebound) == handle && spawns.Read(handle)->count == 1,
        "rejected foreign/stale origin detached a valid population owner");
    const auto replacementOrigin = spawns.Create(copy);
    Check(spawns.Fill(replacementOrigin, [&](ecs::spawn::Handle owner, const ecs::spawn::Definition&) {
            return ecs::PlayerRuntime::SetRegen(rebound, owner);
        }) == 1 && Origin(rebound) == replacementOrigin && spawns.Read(handle)->count == 0 &&
        spawns.Read(replacementOrigin)->count == 1, "origin replacement did not release the old slot exactly once");
    Check(ecs::PlayerRuntime::SetRegen(rebound, replacementOrigin) && spawns.Read(replacementOrigin)->count == 1,
        "same-handle rebinding released its own reservation");
    Check(ecs::PlayerRuntime::SetRegen(rebound, {}) && ecs::PlayerRuntime::SetRegen(rebound, {}) &&
        spawns.Read(replacementOrigin)->count == 0, "repeated origin detach double-released population");
    characters.DestroyCharacter(rebound); spawns.Erase(replacementOrigin);
    Check(spawns.Read(handle)->count == 0 && ecs::SpawnNow(handle) == 1, "detached actor destruction changed another owner");
    rebound = Actors(9001, 65001).front();
    struct OriginObserver {
        std::function<void(entt::entity)> action;
        void Changed(entt::registry&, entt::entity actor) { action(actor); }
    };
    const auto interrupted = spawns.Create(copy);
    {
        OriginObserver observer{[&](entt::entity actor) { if (actor == rebound) spawns.Erase(interrupted); }};
        entt::scoped_connection connection{g_registry.on_destroy<ecs::RegenOrigin>().connect<&OriginObserver::Changed>(observer)};
        Check(spawns.Fill(interrupted, [&](ecs::spawn::Handle owner, const ecs::spawn::Definition&) {
                return ecs::PlayerRuntime::SetRegen(rebound, owner);
            }) == 0, "reentrant retirement accepted an invalidated incoming origin");
    }
    Check(!spawns.Valid(interrupted) && g_registry.valid(rebound) && !g_registry.all_of<ecs::RegenOrigin>(rebound) &&
        spawns.Read(handle)->count == 0, "reentrant origin replacement kept stale state or duplicated release");
    characters.DestroyCharacter(rebound);
    {
        OriginObserver observer{[&](entt::entity actor) {
            if (ecs::PlayerRuntime::GetRaceNum(actor) == 65001) characters.DestroyCharacter(actor);
        }};
        entt::scoped_connection connection{g_registry.on_construct<ecs::RegenOrigin>().connect<&OriginObserver::Changed>(observer)};
        Check(ecs::SpawnNow(handle) == 1 && Actors(9001, 65001).empty() && spawns.Read(handle)->count == 0,
            "construction-time character destruction leaked or double-released a reservation");
    }
    regen_free(); Destroy(9001, 65001);
    Check(spawns.Size() == 0 && Actors(9001, 65001).empty(), "global reset left definitions or characters");

    const auto zero = Write("spawn-zero.json", 0, 65002);
    Check(regen_load(zero.c_str(), 9001, 0, 0) && spawns.Size() == 1 && Actors(9001, 65002).empty(),
        "zero-time global definition spawned immediately");
    Advance(int64_t(pulse.heart.pulse) + 1000);
    Check(Actors(9001, 65002).empty(), "zero-time global definition acquired an implicit deadline");
    Check(regen_load_in_file(zero.c_str(), 9001, 0, 0), "one-shot file loader failed");
    auto once = Actors(9001, 65002);
    Check(once.size() == 1 && !g_registry.all_of<ecs::RegenOrigin>(once.front()) && spawns.Size() == 1,
        "one-shot loader retained a definition or population origin");
    Destroy(9001, 65002); Advance(int64_t(pulse.heart.pulse) + 1000);
    Check(Actors(9001, 65002).empty(), "one-shot actor unexpectedly respawned");
    Check(regen_do(zero.c_str(), 9001, 0, 0, entt::null, true) && Actors(9001, 65002).size() == 1 && spawns.Size() == 1,
        "one-shot regen_do changed zero-time semantics");
    Destroy(9001, 65002); regen_free();

    std::vector<std::string> groupFiles;
    for (const auto& [kind, vnum] : std::vector<std::pair<std::string, int>>{{"group",62001},{"group_group",62002}}) {
        const auto file = root / ("spawn-" + kind + ".json");
        std::ofstream(file) << "{\"regens\":[{\"type\":\"" << kind << "\",\"x\":10,\"y\":10,\"range_x\":1,\"range_y\":1,\"dir\":1,\"time\":2,\"count\":1,\"vnum\":" << vnum << "}]}";
        groupFiles.push_back(file.string());
        Check(regen_load(groupFiles.back().c_str(), 9001, 0, 0), "real group/group-group loader failed");
        auto leaders = Actors(9001, 65001), followers = Actors(9001, 65002);
        Check(leaders.size() == 1 && followers.size() == 1 && spawns.Size() == 1,
            "one logical group slot did not create its two real members");
        const auto leader = leaders.front(), follower = followers.front();
        const auto groupOrigin = Origin(leader);
        const auto party = ecs::SocialSystem::GetParty(leader);
        Check(spawns.Read(groupOrigin)->count == 1 && !g_registry.all_of<ecs::RegenOrigin>(follower) &&
            party != entt::null && party == ecs::SocialSystem::GetParty(follower) && PartySystem::GetMemberCount(party) == 2,
            "group population was counted per member or its real party was not linked");
        characters.DestroyCharacter(follower);
        Check(!g_registry.valid(follower) && spawns.Read(groupOrigin)->count == 1 && PartySystem::GetMemberCount(party) == 1,
            "follower destruction released the logical group population");
        characters.DestroyCharacter(leader);
        Check(!g_registry.valid(leader) && !g_registry.valid(party) && spawns.Read(groupOrigin)->count == 0,
            "leader destruction did not release its group slot and party");
        const auto groupDue = spawns.Read(groupOrigin)->duePulse;
        Advance(groupDue - 1);
        Check(Actors(9001, 65001).empty() && Actors(9001, 65002).empty(), "group respawned before its deadline");
        Advance(groupDue); leaders = Actors(9001, 65001); followers = Actors(9001, 65002);
        Check(leaders.size() == 1 && followers.size() == 1 && leaders.front() != leader && followers.front() != follower &&
            Origin(leaders.front()) == groupOrigin && !g_registry.all_of<ecs::RegenOrigin>(followers.front()) &&
            spawns.Read(groupOrigin)->count == 1, "scheduled group refill changed member generations or logical population");
        Check(ecs::SpawnNow(groupOrigin) == 0 && Actors(9001, 65001).size() == 1 && Actors(9001, 65002).size() == 1,
            "full logical group population spawned additional members");
        regen_free(); Destroy(9001, 65002); Destroy(9001, 65001);
        Check(spawns.Size() == 0 && !g_registry.view<ecs::PartyState>().size(), "global group cleanup left a definition or party");
    }
    const auto exceptionFile = root / "spawn-exception.json";
    std::ofstream(exceptionFile) << R"({"regens":[{"type":"exception","x":1,"y":1,"range_x":1,"range_y":1}]})";
    Check(regen_load(exceptionFile.string().c_str(), 9001, 5000, 6000) && is_regen_exception(100, 100) &&
        is_regen_exception(0, 0) && is_regen_exception(200, 200) && !is_regen_exception(201, 100) &&
        !is_regen_exception(5100, 6100), "exception loader changed absolute coordinates or inclusive bounds");
    regen_free(); Check(!is_regen_exception(100, 100), "global reset retained exception rows");

    const auto dungeon = dungeons.Create(9002);
    Check(dungeon != entt::null, "real dungeon fixture creation failed");
    const auto dungeonId = DungeonSystem::Find(dungeon)->id;
    const auto dungeonIndex = DungeonSystem::GetMapIndex(dungeon);
    Check(regen_do(recurring.c_str(), dungeonIndex, 0, 0, dungeon, false), "recurring dungeon loader failed");
    auto dungeonActors = Actors(dungeonIndex, 65001);
    Check(dungeonActors.size() == 1 && DungeonSystem::CountMonster(dungeon) == 1,
        "dungeon spawn did not establish its real membership");
    const auto dungeonHandle = Origin(dungeonActors.front());
    DungeonSystem::ClearRegen(dungeon);
    Check(!spawns.Valid(dungeonHandle) && spawns.Size() == 0, "dungeon clear retained its scheduled definition");
    Destroy(dungeonIndex, 65001); Advance(int64_t(pulse.heart.pulse) + 1000);
    Check(Actors(dungeonIndex, 65001).empty() && DungeonSystem::CountMonster(dungeon) == 0,
        "cleared dungeon spawn revived after a stale origin release");
    Check(regen_do(zero.c_str(), dungeonIndex, 0, 0, dungeon, false), "zero-time dungeon loader failed");
    auto zeroDungeonActors = Actors(dungeonIndex, 65002);
    Check(zeroDungeonActors.size() == 1, "zero-time dungeon definition did not perform its initial fill");
    const auto zeroDungeon = Origin(zeroDungeonActors.front());
    const auto zeroRecord = spawns.Read(zeroDungeon);
    Check(zeroRecord && zeroRecord->scheduled, "zero-time dungeon first deadline missing");
    Destroy(dungeonIndex, 65002); Advance(zeroRecord->duePulse);
    Check(Actors(dungeonIndex, 65002).size() == 1 && !spawns.Read(zeroDungeon)->scheduled,
        "zero-time dungeon did not execute exactly its final scheduled refill");
    Destroy(dungeonIndex, 65002); Advance(int64_t(pulse.heart.pulse) + 1000);
    Check(Actors(dungeonIndex, 65002).empty(), "zero-time dungeon continued periodic respawns");
    DungeonSystem::ClearRegen(dungeon);
    Check(!spawns.Valid(zeroDungeon), "dungeon clear retained its unscheduled zero-time definition");
    for (const auto& groupFile : groupFiles) {
        Check(regen_do(groupFile.c_str(), dungeonIndex, 0, 0, dungeon, false), "dungeon group loader failed");
        auto leaders = Actors(dungeonIndex, 65001), followers = Actors(dungeonIndex, 65002);
        Check(leaders.size() == 1 && followers.size() == 1 && DungeonSystem::CountMonster(dungeon) == 2,
            "dungeon group members were not counted as real dungeon monsters");
        const auto groupOrigin = Origin(leaders.front());
        Check(spawns.Read(groupOrigin)->count == 1 && !g_registry.all_of<ecs::RegenOrigin>(followers.front()),
            "dungeon group population did not belong only to its leader");
        DungeonSystem::ClearRegen(dungeon);
        Check(!spawns.Valid(groupOrigin), "dungeon group clear retained the scheduled logical slot");
        Destroy(dungeonIndex, 65002); Destroy(dungeonIndex, 65001);
        Advance(int64_t(pulse.heart.pulse) + 1000);
        Check(Actors(dungeonIndex, 65001).empty() && Actors(dungeonIndex, 65002).empty() &&
            DungeonSystem::CountMonster(dungeon) == 0 && spawns.Size() == 0,
            "cleared dungeon group respawned or stale members changed population");
    }
    dungeons.Destroy(dungeonId);
    Check(!maps.MapRuntime().Find(dungeonIndex) && !spawns.Valid(zeroDungeon) && !g_registry.valid(dungeon),
        "dungeon destruction retained map, spawn or dungeon generations");

    const auto source = maps.MapRuntime().Find(9001);
    const auto oldMap = ecs::MapInstances().Create(source);
    Check(bool(oldMap) && regen_load(recurring.c_str(), oldMap.index, 0, 0), "private spawn fixture failed");
    auto tenants = Actors(oldMap.index, 65001);
    Check(tenants.size() == 1, "private-map definition did not spawn a character");
    const auto oldSpawn = Origin(tenants.front());
    Check(ecs::MapInstances().Retire(oldMap.map) && !spawns.Valid(oldSpawn),
        "private-map retirement retained a spawn definition");
    maps.MapRuntime().RecyclePrivate(source, oldMap.index);
    const auto replacement = ecs::MapInstances().Create(source);
    Check(replacement.index == oldMap.index && replacement.map != oldMap.map, "private index reuse did not change generation");
    Advance(int64_t(pulse.heart.pulse) + 1000);
    Check(ecs::SpawnNow(oldSpawn) == 0 && Actors(replacement.index, 65001).empty(),
        "stale spawn generation entered a replacement map");
    Check(ecs::MapInstances().Retire(replacement.map) && spawns.Size() == 0, "replacement cleanup retained a spawn record");
    Check(ecs::character_timers::Size() == 0, "spawn lifecycle fixture left character timers behind");
    ecs::character_timers::Clear();
    ecs::timers::Clear();
    Check(g_registry.view<ecs::MobDataRef>().size() == 0, "spawn lifecycle fixture left real mobs behind");
    std::cout << "SPAWN_LIFECYCLE_PASSED checks=" << checks
        << " real_loader=1 real_mobs=1 death_disposal=1 direct_destroy=1 registry_destroy=1"
        << " scheduled_respawn=1 group_population=1 group_group=1 dungeon_group_clear=1 exceptions=1"
        << " zero_global=1 zero_dungeon=1 one_shot=1 dungeon_clear=1 map_generation=1\n";
    return 0;
}
