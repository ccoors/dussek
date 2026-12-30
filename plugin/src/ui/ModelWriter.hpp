#pragma once
// How WindowModel's three files write a Snapshot: the texts kept, the items' fields set.
#include "Params.hpp"
#include "Tooltip.hpp"
#include "WindowModel.hpp"

namespace pe {

class WindowModel::Writer {
public:
    explicit Writer(Snapshot& s)
        : fS(s)
    {
    }

    const char* keep(std::string text) { return fS.held->words.emplace_back(std::move(text)).c_str(); }

    PeItem& item(uint32_t id, uint32_t kind, uint32_t place, const char* name)
    {
        PeItem i {};
        i.id = id;
        i.kind = kind;
        i.place = place;
        i.name = name;
        return fS.items.emplace_back(i);
    }
    PeItem* last() { return &fS.items.back(); }
    static void tip(PeItem& i, const char* title, const char* body, const char* gestures)
    {
        i.title = title;
        i.tip = body;
        i.gestures = gestures;
    }
    void heading(uint32_t place, const char* title) { item(kItemText + fTexts++, PE_ITEM_HEADING, place, title); }
    void text(PeTextStyle style, std::string t)
    {
        item(kItemText + fTexts++, PE_ITEM_TEXT, PE_AT_TAB, keep(std::move(t))).value = (float)style;
    }

    static PeChoice choice(const char* text, int32_t code, bool chosen = false, const char* group = nullptr)
    {
        return { text, group, nullptr, nullptr, code, chosen, false, false };
    }
    /// one of a menu's values, not something it does
    static PeChoice value(const char* text, int32_t code, bool chosen, const char* group = nullptr)
    {
        return { text, group, nullptr, nullptr, code, chosen, false, true };
    }
    void choices(PeItem& i, std::vector<PeChoice> c)
    {
        const auto& kept = fS.held->choices.emplace_back(std::move(c));
        i.choices = kept.data();
        i.choice_count = (uint32_t)kept.size();
    }
    /// what a right-click offers for the target; `before`: the axis' name on the pad
    void learnable(const MidiMap& m, uint32_t target, const std::string& before, std::vector<PeChoice>& out)
    {
        int32_t k = 0;
        for (const std::string& t : learnMenuItems(m, target))
            out.push_back(choice(keep(before + t), (int32_t)target * 4 + k++));
    }
    void learn(PeItem& i, std::vector<PeChoice> c)
    {
        const auto& kept = fS.held->choices.emplace_back(std::move(c));
        i.learn = kept.data();
        i.learn_count = (uint32_t)kept.size();
    }

private:
    Snapshot& fS;
    uint32_t fTexts = 0;
};

} // namespace pe
