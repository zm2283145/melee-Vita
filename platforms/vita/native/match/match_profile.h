#pragma once

#define MATCH_PROFILE 1
enum MatchMetric {
    ProfileFrame = 1, ProfileUpdate, ProfileDraw, ProfileGround, ProfileItems,
    ProfileFence, ProfileMix, ProfileReady, ProfileOutput, ProfilePixels,
    ProfileScanout, ProfileOpen, ProfileScan, ProfileWrite, ProfileClose
};
void match_metric(enum MatchMetric id, unsigned value);
