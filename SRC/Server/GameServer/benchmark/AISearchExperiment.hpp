#pragma once
#include <string>
namespace nexoria::benchmark {
// Offline command only: exits before normal configuration, SQL and sockets.
int RunAISearchExperiment(const std::string& fixtureRoot,bool measure,bool mobHeavyOnly=false);
void AllowAISearchExperimentMaps();
int RunAIRuntimeExperiment(const std::string& fixtureRoot,bool measure);
int RunMapRuntimeExperiment(const std::string& fixtureRoot);
}
