#ifndef _LongRunMonitor_H
#define _LongRunMonitor_H

#include "Common.h"
#include <set>
#include <map>
#include <string>

#define LONGRUN_PRIORITY_COUNT 19

enum LongRunSection
{
    LONGRUN_SECTION_SESSIONS = 0,
    LONGRUN_SECTION_AUCTIONS,
    LONGRUN_SECTION_MAP_SYSTEM,
    LONGRUN_SECTION_ASYNC_QUERIES,
    LONGRUN_SECTION_BOT_MANAGER,
    LONGRUN_SECTION_TERRAIN,
    LONGRUN_SECTION_COUNT
};

class LongRunMonitor
{
    public:
        LongRunMonitor() {}
        virtual ~LongRunMonitor() {}

        static LongRunMonitor& instance()
        {
            static LongRunMonitor instance;
            return instance;
        }

        void AddSection(uint32 section, uint32 ms);
        void Update(uint32 diffMs, uint32 totalMs);

        void OnActivitySample(uint32 setpoint, float p, float i, float d, float output, float beforeClamp, float afterRateLimit);

        bool HasActivityOverride() const { return m_activityOverride >= 0.0f; }
        float GetActivityOverride() const { return m_activityOverride; }
        void SetActivityOverride(float percentage);
        void AddMarker(std::string const& marker);

 private:
        void ResetWindow();
        void Flush();
        void CollectBots();
        void CollectSections();
        void CollectWorld();

        uint64 m_windowDiffMs = 0;
        uint64 m_windowTotalMs = 0;
        uint32 m_windowTicks = 0;
        uint32 m_windowMaxDiff = 0;
        uint64 m_sectionMs[LONGRUN_SECTION_COUNT] = {};

        uint32 m_setpoint = 0;
        float m_lastP = 0.0f;
        float m_lastI = 0.0f;
        float m_lastD = 0.0f;
        float m_lastOutput = 0.0f;
        float m_lastBeforeClamp = 0.0f;
        float m_lastAfterRateLimit = 0.0f;
        bool m_haveActivitySample = false;

        float m_activityOverride = -1.0f;
        std::string m_pendingMarker;

        std::map<uint32, uint32> m_botFirstSeenUptime;
        std::set<uint32> m_botsOnlinePrev;
        std::set<uint64> m_gridsSeen;

        uint32 m_botsOnline = 0;
        uint32 m_botsActive = 0;
        uint32 m_botPriority[LONGRUN_PRIORITY_COUNT] = {};
        uint32 m_botsSampled = 0;
        uint32 m_meanBotAgeSec = 0;
        uint32 m_logins = 0;
        uint32 m_logouts = 0;
        uint64 m_aiValues = 0;
        uint64 m_aiTriggers = 0;
        uint64 m_aiActions = 0;

        uint32 m_mapsLoaded = 0;
        uint32 m_instancesLoaded = 0;
        uint32 m_continentInstances = 0;
        uint32 m_gridsLoadedNow = 0;
        uint32 m_groups = 0;
        uint32 m_dbQueue = 0;
        uint32 m_auctions = 0;
        uint32 m_topMaps[3] = {};
        uint32 m_topMapInstances[3] = {};
        uint32 m_topMapMs[3] = {};
};

#define sLongRunMonitor LongRunMonitor::instance()

#endif
