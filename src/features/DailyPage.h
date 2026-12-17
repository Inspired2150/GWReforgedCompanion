#pragma once

#include "../core/Feature.h"

// The Companion window's page for today's Zaishen quests: where each one is, whether you can go there yet, and buttons to be
// taken or led there.
class DailyPage : public Feature {
public:
    static DailyPage& Instance()
    {
        static DailyPage instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Daily Quests"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CALENDAR_DAY; }

    void Init() override;

private:
    void DrawPage();
};
