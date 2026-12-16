#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string_view>
#include "Controller.h"

namespace helmets {

// Назви KYWD однакові для локалізацій. Стороннім локаціям достатньо
// вказати відповідний тип з базової гри.
struct PlaceTags {
    bool town{}, room{}, unsafe{};
    void add(std::string_view id) {
        if (!id.starts_with("LocType")) return;
        id.remove_prefix(7);
        if (id=="City" || id=="Town") town=true;
        else if (id=="Inn" || id=="Store" || id=="House" || id=="PlayerHouse" ||
                 id=="Temple" || id=="Castle" || id=="StewardsDwelling" ||
                 id=="Guild" || id=="Barracks") room=true;
        else if (id=="Dungeon" || id=="Clearable" || id=="Jail" || id=="Cemetery" ||
                 id=="Mine" || id=="MilitaryFort" || id=="Shipwreck" ||
                 id=="DraugrCrypt" || id=="FalmerHive" || id=="DwarvenAutomatons" ||
                 id.ends_with("Camp") || id.ends_with("Lair") || id.ends_with("Nest") ||
                 id=="AnimalDen") unsafe=true;
    }
};

struct Place {
    std::uint32_t location{};
    bool interior{};
    bool municipal{};
    bool operator==(const Place&) const = default;
};

// У Skyrim.esm ці CELL отримали мирні ознаки від будинку, казарми
// або гільдії. Винятки стосуються тільки окремих приміщень.
constexpr bool unsafeRoom(std::uint32_t cell) {
    switch (cell) {
    case 0x0580A2: // WhiterunJail02
    case 0x05D010: // MorthalGuardhouseJail
    case 0x0EB440: // DawnstarBarracksJail
    case 0x0EF324: // FalkreathBarracksJail
    case 0x0DD216: // SolitudeHalloftheDeadCatacombs
    case 0x03D35A: // HonningbrewMeadery02
    case 0x0C5AA0: // HonningbrewMeadery03
    case 0x02BCD7: // WinterholdCollegeMidden01
    case 0x0AE783: // WinterholdCollegeMidden02
        return true;
    default: return false;
    }
}

// Вулиці одного міста утворюють одну зону. Для приміщення потрібна
// власна мирна ознака, бо під містом можуть стояти ще й підземелля.
template<class Location, class ReadTags>
Place classify(const Location* node, bool interior, ReadTags read, std::uint32_t cell=0) {
    // Невідома кімната та дика місцевість мають різні стани.
    const Place other{0,interior,false};
    if (interior && unsafeRoom(cell)) return other;
    Place result=other;
    for (int depth=0; node; ++depth, node=node->parentLoc) {
        if (depth>=12) return other; // Пошкоджений або циклічний ланцюжок.
        const PlaceTags tags=read(*node);
        if (tags.unsafe) return other;
        if (interior) {
            if (!depth && !tags.room) return other;
            if (!depth) result.location=node->GetFormID();
            if (tags.town) result.municipal=true;
        } else if (tags.town) {
            result={node->GetFormID(),false,true};
        }
    }
    return result;
}

class Visits {
    // Обробники подій лише відкладають одну перевірку. З 3D працює задача SKSE.
    std::atomic_int64_t due{};
    std::atomic_bool blocked{};
    Place last{};
    bool initial{true};
public:
    static std::int64_t now() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    }
    void reset() {
        due=0;
        blocked=false;
        initial=true;
        last={};
    }
    void changed(bool occupied, std::int64_t time=now()) {
        if (occupied) blocked=true;
        due=time+450;
    }
    void veto() { if (due.load()) blocked=true; }
    bool pending() const { return due.load()!=0; }
    bool different(Place place) const { return place!=last; }
    bool ready() const {
        const auto deadline=due.load();
        return deadline && now()>=deadline;
    }
    bool take(bool paused, std::int64_t time=now()) {
        auto deadline=due.load();
        if (!deadline || time<deadline) return false;
        return due.compare_exchange_strong(deadline,paused ? time+450 : 0) && !paused;
    }
    Motion arrive(Place here, bool allow, bool carrying, Options options) {
        const bool skip=blocked.exchange(false);
        const bool start=!initial && different(here) && allow && !skip;
        const bool leaving=last.municipal && !here.interior && !here.location;
        // Завантаження збереження встановлює вихідну точку без жесту.
        initial=false;
        last=here;
        if (!start) return Motion::none;
        if (carrying) return leaving && options.wilderness ? Motion::putOn : Motion::none;
        if (!here.location || !(here.interior ? options.indoor : options.town)) return Motion::none;
        return Motion::remove;
    }
};
} // namespace helmets
