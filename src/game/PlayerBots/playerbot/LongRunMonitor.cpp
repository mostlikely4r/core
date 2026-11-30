#include "LongRunMonitor.h"

#include "playerbot/playerbot.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "PlayerbotAI.h"
#include "RandomPlayerbotMgr.h"
#include "TravelMgr.h"
#include "MemoryMonitor.h"
#include "Player.h"
#include "World.h"
#include "Map.h"
#include "MapManager.h"
#include "ObjectMgr.h"
#include "AuctionHouseMgr.h"
#include "Database/DatabaseEnv.h"

#include <sstream>
#include <iomanip>
#include <algorithm>
#include <ctime>

#if PLATFORM == PLATFORM_WINDOWS
#include "windows.h"
#include "psapi.h"
#endif

static float LongRunGridWorld(uint32 grid)
{
    return ((float)grid - CENTER_GRID_ID) * SIZE_OF_GRIDS + CENTER_GRID_OFFSET;
}

void LongRunMonitor::AddSection(uint32 section, uint32 ms)
{
    if (section < LONGRUN_SECTION_COUNT)
        m_sectionMs[section] += ms;
}

void LongRunMonitor::OnActivitySample(uint32 setpoint, float p, float i, float d, float output, float beforeClamp, float afterRateLimit)
{
    m_setpoint = setpoint;
    m_lastP = p;
    m_lastI = i;
    m_lastD = d;
    m_lastOutput = output;
    m_lastBeforeClamp = beforeClamp;
    m_lastAfterRateLimit = afterRateLimit;
    m_haveActivitySample = true;
}

void LongRunMonitor::AddMarker(std::string const& marker)
{
    if (m_pendingMarker.empty())
        m_pendingMarker = marker;
    else
        m_pendingMarker += " " + marker;
}

void LongRunMonitor::SetActivityOverride(float percentage)
{
    m_activityOverride = percentage;

    std::ostringstream out;
    if (percentage < 0.0f)
        out << "activity=auto";
    else
        out << "activity=" << std::fixed << std::setprecision(1) << percentage;

    AddMarker(out.str());
    Flush();
}

void LongRunMonitor::Update(uint32 diffMs, uint32 totalMs)
{
    m_windowDiffMs += diffMs;
    m_windowTotalMs += totalMs;
    ++m_windowTicks;

    uint32 currentDiff = sWorld.GetCurrentDiff();
    if (currentDiff > m_windowMaxDiff)
        m_windowMaxDiff = currentDiff;

    if (m_windowDiffMs >= 60000)
        Flush();
}

void LongRunMonitor::ResetWindow()
{
    m_windowDiffMs = 0;
    m_windowTotalMs = 0;
    m_windowTicks = 0;
    m_windowMaxDiff = 0;
    for (uint32 i = 0; i < LONGRUN_SECTION_COUNT; ++i)
        m_sectionMs[i] = 0;
}

void LongRunMonitor::CollectBots()
{
    std::set<uint32> online;
    uint32 active = 0;
    uint32 priority[32] = {};
    uint64 aiValues = 0;
    uint64 aiTriggers = 0;
    uint64 aiActions = 0;
    uint32 sampled = 0;

    sRandomPlayerbotMgr.ForEachPlayerbot([&](Player* bot)
    {
        PlayerbotAI* ai = bot->GetPlayerbotAI();

        if (!ai)
            return;

        online.insert(bot->GetObjectGuid().GetCounter());

        if (ai->AllowActivity())
            ++active;

        uint32 priorityType = (uint32)ai->GetPriorityType();
        if (priorityType < 32)
            ++priority[priorityType];

        if (sampled < 40 && ai->GetAiObjectContext())
        {
            aiValues += ai->GetAiObjectContext()->CreatedValueCount();
            aiTriggers += ai->GetAiObjectContext()->CreatedTriggerCount();
            aiActions += ai->GetAiObjectContext()->CreatedActionCount();
            ++sampled;
        }
    });

    uint32 uptime = (uint32)(sWorld.GetGameTime() - sWorld.GetStartTime());

    uint32 logins = 0;
    for (auto const& guid : online)
    {
        if (!m_botsOnlinePrev.count(guid))
            ++logins;

        if (!m_botFirstSeenUptime.count(guid))
            m_botFirstSeenUptime[guid] = uptime;
    }

    uint32 logouts = 0;
    for (auto const& guid : m_botsOnlinePrev)
        if (!online.count(guid))
            ++logouts;

    for (auto it = m_botFirstSeenUptime.begin(); it != m_botFirstSeenUptime.end();)
    {
        if (!online.count(it->first))
            it = m_botFirstSeenUptime.erase(it);
        else
            ++it;
    }

    uint64 ageSum = 0;
    for (auto const& entry : m_botFirstSeenUptime)
        ageSum += uptime > entry.second ? uptime - entry.second : 0;

    m_botsOnline = (uint32)online.size();
    m_botsActive = active;
    for (uint32 i = 0; i < LONGRUN_PRIORITY_COUNT; ++i)
        m_botPriority[i] = priority[i];
    m_botsSampled = sampled;
    m_aiValues = sampled ? aiValues / sampled : 0;
    m_aiTriggers = sampled ? aiTriggers / sampled : 0;
    m_aiActions = sampled ? aiActions / sampled : 0;
    m_meanBotAgeSec = m_botsOnline ? (uint32)(ageSum / m_botsOnline) : 0;
    m_logins = logins;
    m_logouts = logouts;
    m_botsOnlinePrev = online;
}

void LongRunMonitor::CollectSections()
{
    for (uint32 i = 0; i < 3; ++i)
    {
        m_topMaps[i] = 0;
        m_topMapInstances[i] = 0;
        m_topMapMs[i] = 0;
    }

    for (auto const& mapPair : sMapMgr.Maps())
    {
        Map* map = mapPair.second;

        if (!map || !map->GetAverageUpdateTimeSamples10s())
            continue;

        uint32 ms = (uint32)map->GetAverageUpdateTimeMs10s();

        for (uint32 i = 0; i < 3; ++i)
        {
            if (ms > m_topMapMs[i])
            {
                for (uint32 j = 2; j > i; --j)
                {
                    m_topMapMs[j] = m_topMapMs[j - 1];
                    m_topMaps[j] = m_topMaps[j - 1];
                    m_topMapInstances[j] = m_topMapInstances[j - 1];
                }

                m_topMapMs[i] = ms;
                m_topMaps[i] = map->GetId();
                m_topMapInstances[i] = map->GetInstanceId();
                break;
            }
        }
    }
}

void LongRunMonitor::CollectWorld()
{
    uint32 maps = 0;
    uint32 instances = 0;
    uint32 continents = 0;
    uint32 gridsNow = 0;

    for (auto const& mapPair : sMapMgr.Maps())
    {
        Map* map = mapPair.second;

        if (!map)
            continue;

        ++maps;

        if (map->GetInstanceId())
            ++instances;
        else if (map->IsContinent())
            ++continents;

        uint32 mapId = map->GetId();
        uint32 instanceId = map->GetInstanceId();

        for (uint32 gx = 0; gx < MAX_NUMBER_OF_GRIDS; ++gx)
            for (uint32 gy = 0; gy < MAX_NUMBER_OF_GRIDS; ++gy)
                if (map->IsLoaded(LongRunGridWorld(gx), LongRunGridWorld(gy)))
                {
                    ++gridsNow;

                    uint64 key = ((uint64)(instanceId ? 0x8000 | mapId : mapId) << 32) | ((uint64)gx << 16) | gy;
                    m_gridsSeen.insert(key);
                }
    }

    uint32 groups = 0;
    for (auto it = sObjectMgr.GetGroupMapBegin(); it != sObjectMgr.GetGroupMapEnd(); ++it)
        ++groups;

    m_mapsLoaded = maps;
    m_instancesLoaded = instances;
    m_continentInstances = continents;
    m_gridsLoadedNow = gridsNow;
    m_groups = groups;
    m_dbQueue = CharacterDatabase.GetDelayQueueSize();
    m_auctions = sAuctionMgr.GetTotalAuctionCount();
}

void LongRunMonitor::Flush()
{
    if (!sPlayerbotAIConfig.hasLog("longrun.csv"))
    {
        ResetWindow();
        return;
    }

    CollectBots();
    CollectSections();
    CollectWorld();

    time_t now = time(nullptr);
    char timeBuf[32];
    std::strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S", localtime(&now));

    uint32 uptime = (uint32)(sWorld.GetGameTime() - sWorld.GetStartTime());

    uint64 totalMs = m_windowTotalMs;
    uint64 partsMs = 0;
    for (uint32 i = 0; i < LONGRUN_SECTION_COUNT; ++i)
        partsMs += m_sectionMs[i];
    uint64 otherMs = totalMs > partsMs ? totalMs - partsMs : 0;

    uint64 privateBytes = 0;
    uint64 workingSet = 0;
    uint64 pageFaults = 0;
#if PLATFORM == PLATFORM_WINDOWS
    PROCESS_MEMORY_COUNTERS_EX pmc;
    memset(&pmc, 0, sizeof(pmc));
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc));
    privateBytes = pmc.PrivateUsage;
    workingSet = pmc.WorkingSetSize;
    pageFaults = pmc.PageFaultCount;
#endif

    HeapSnapshot heap = sHeapWatch.GetSnapshot();

    std::ostringstream out;
    out << timeBuf << ",";
    out << uptime << ",";
    out << sWorld.GetCurrentDiff() << ",";
    out << sWorld.GetAverageDiff() << ",";
    out << m_windowMaxDiff << ",";
    out << m_setpoint << ",";

    out << std::fixed << std::setprecision(3);
    out << m_lastP << "," << m_lastI << "," << m_lastD << "," << m_lastOutput << ",";
    out << m_lastBeforeClamp << "," << m_lastAfterRateLimit << ",";
    out << m_activityOverride << ",";

    out << m_botsOnline << ",";
    out << m_botsActive << ",";
    for (uint32 i = 0; i < LONGRUN_PRIORITY_COUNT; ++i)
        out << m_botPriority[i] << ",";
    out << m_meanBotAgeSec << ",";
    out << m_logins << ",";
    out << m_logouts << ",";

    out << m_sectionMs[LONGRUN_SECTION_SESSIONS] << ",";
    out << m_sectionMs[LONGRUN_SECTION_AUCTIONS] << ",";
    out << m_sectionMs[LONGRUN_SECTION_MAP_SYSTEM] << ",";
    out << m_sectionMs[LONGRUN_SECTION_ASYNC_QUERIES] << ",";
    out << m_sectionMs[LONGRUN_SECTION_BOT_MANAGER] << ",";
    out << m_sectionMs[LONGRUN_SECTION_TERRAIN] << ",";
    out << otherMs << ",";
    out << totalMs << ",";
    out << m_windowTicks << ",";

    for (uint32 i = 0; i < 3; ++i)
        out << m_topMaps[i] << "," << m_topMapInstances[i] << "," << m_topMapMs[i] << ",";

    out << m_mapsLoaded << ",";
    out << m_instancesLoaded << ",";
    out << m_continentInstances << ",";
    out << sMemoryMonitor.GetCount(OBJECT_COUNTER_CREATURE_GENERIC) << ",";
    out << sMemoryMonitor.GetCount(OBJECT_COUNTER_CREATURE_PET) << ",";
    out << sMemoryMonitor.GetCount(OBJECT_COUNTER_CREATURE_TOTEM) << ",";
    out << sMemoryMonitor.GetCount(OBJECT_COUNTER_CREATURE_TEMP_SUMMON) << ",";
    out << sMemoryMonitor.GetCount(OBJECT_COUNTER_GAMEOBJECT) << ",";
    out << sMemoryMonitor.GetCount(OBJECT_COUNTER_ITEM) << ",";
    out << sMemoryMonitor.GetCount(OBJECT_COUNTER_CORPSE) << ",";
    out << sMemoryMonitor.GetCount(OBJECT_COUNTER_DYNAMICOBJECT) << ",";
    out << m_auctions << ",";
    out << m_groups << ",";
    out << m_dbQueue << ",";

    out << m_aiValues << ",";
    out << m_aiTriggers << ",";
    out << m_aiActions << ",";
    out << m_botsSampled << ",";

    std::pair<uint32, uint32> metrics = sRandomPlayerbotMgr.GetPerformanceMetricCensus();
    out << metrics.first << "," << metrics.second << ",";

    out << (privateBytes / 1048576) << ",";
    out << (workingSet / 1048576) << ",";
    out << pageFaults << ",";

    out << (heap.busy / 1048576) << ",";
    out << (heap.free / 1048576) << ",";
    out << (heap.privateBytes / 1048576) << ",";
    out << heap.privateRegions << ",";
    out << heap.mode << ",";
    out << heap.walkMs << ",";

    out << m_gridsLoadedNow << ",";
    out << m_gridsSeen.size() << ",";
    out << "\"" << sTravelMgr.GetCacheCensus() << "\",";
    out << "\"" << m_pendingMarker << "\"";

    sPlayerbotAIConfig.log("longrun.csv", "%s", out.str().c_str());

    m_pendingMarker.clear();
    ResetWindow();
}
