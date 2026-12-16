#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <array>
#include <optional>
#include <string_view>
#include <vector>

namespace helmets::probe {

// Це маски BOD2. Індекси BipedAnim до маски не додаємо.
constexpr bool candidate(std::uint32_t mask) {
    return (mask & 0x803u) != 0; // голова, волосся або довге волосся
}
constexpr bool isolated(std::uint32_t mask) {
    return mask && !(mask & ~0x7803u); // додатково вуха, обруч і рот
}

// Маска шкіри теж може містити біт голови. Комбіновані обладунки
// без окремого шолома не беремо навіть за наявності моделі у слоті 30.
constexpr bool helmetSlot(unsigned index, std::uint32_t mask, bool skin) {
    return !skin && index < 32 && ((1u << index) & mask & 0x7803u) && candidate(mask);
}

// Деякі моди реєструють порожній варіант для бороди або брів.
// Для основних частин відсутність геометрії завжди зупиняє підміну.
constexpr bool allowMissingPart(bool essential, bool hasModel, bool extra) {
    return extra || (!essential && !hasModel);
}

// Перевіряємо лише шлях до батьківського вузла включно з проміжними
// вузлами. Прихованим може бути сам FaceGen, але не весь персонаж.
template<class Object>
bool visiblePath(Object* node, Object* root, bool allowHiddenRoot = false) {
    for (int depth = 0; node && depth < 96; ++depth, node = node->parent) {
        if (node == root) return allowHiddenRoot || !node->GetAppCulled();
        if (node->GetAppCulled()) return false;
    }
    return false;
}

// Працюємо з чинним ARMO з BipedAnim. Якщо для статі персонажа поля
// немає, використовуємо єдину модель, яку автор призначив предмету.
constexpr std::optional<unsigned> worldSlot(bool female, bool maleModel, bool femaleModel) {
    if (!maleModel && !femaleModel) return std::nullopt;
    return femaleModel && (female || !maleModel) ? 1u : 0u;
}

constexpr bool modelPath(std::string_view path) {
    if (path.size() < 5 || path.front() == '/' || path.front() == '\\' ||
        path.find(':') != path.npos || path.find("..") != path.npos) return false;
    auto suffix = path.substr(path.size()-4);
    return suffix[0] == '.' && (suffix[1] == 'n' || suffix[1] == 'N') &&
        (suffix[2] == 'i' || suffix[2] == 'I') && (suffix[3] == 'f' || suffix[3] == 'F');
}

using Point = std::array<float, 3>;

// Розміри потрібні для посадки. Усі частини мають одну опору й один
// масштаб. Лічильники вдягненої моделі, UV та назви текстур не потрібні.
struct GroundBounds {
    Point low{}, high{};
    unsigned count{};

    bool add(Point center, float radius, unsigned vertices, unsigned triangles,
             bool skinned, bool animated, bool collision) {
        if (count >= 64 || vertices < 3 || !triangles || skinned || animated || collision ||
            !std::isfinite(radius) || radius <= 0 || radius > 32) return false;
        for (float value : center)
            if (!std::isfinite(value) || std::abs(value) > 10000) return false;
        for (unsigned i=0; i<3; ++i) {
            const float from = center[i] - radius, to = center[i] + radius;
            low[i] = count ? std::min(low[i],from) : from;
            high[i] = count ? std::max(high[i],to) : to;
        }
        ++count;
        return true;
    }

    Point center() const {
        return {(high[0]+low[0])*.5f, (high[1]+low[1])*.5f, (high[2]+low[2])*.5f};
    }
    float radius() const {
        return .5f * std::max({high[0]-low[0], high[1]-low[1], high[2]-low[2]});
    }
    std::optional<float> fitScale(float wornRadius) const {
        const float r = radius();
        if (!count || !std::isfinite(r) || r < 4 || r > 32) return std::nullopt;
        const float scale = wornRadius / r;
        // У скінених моделей буває нульовий радіус. Тоді лишаємо
        // розмір предмета, який автор задав у його власному NIF.
        return std::isfinite(scale) && scale >= .75f && scale <= 1.25f ? scale : 1.f;
    }
};

// Один обхід для підготовки. До apply нічого у сцені не змінюється.
// Ptr утримує вузол живим до скасування, не зберігаємо сирих адрес між сеансами.
template<class Ptr>
class Visibility {
    struct Entry {
        Ptr node;
        Ptr parent;
        bool before, target;
    };
    std::vector<Entry> entries;
    bool applied{};

    static bool matches(const Entry& e, bool hidden) {
        return e.node->parent == e.parent.get() && e.node->GetAppCulled() == hidden;
    }
public:
    bool plan(const Ptr& node, bool hidden) {
        if (applied || !node || !node->parent) return false;
        for (const auto& e : entries)
            if (e.node.get() == node.get()) return e.target == hidden;
        entries.push_back({node, Ptr{node->parent}, node->GetAppCulled(), hidden});
        return true;
    }
    bool ready() const {
        return !entries.empty() && std::all_of(entries.begin(), entries.end(), [this](const auto& e) {
            return matches(e, applied ? e.target : e.before);
        });
    }
    bool apply() {
        if (applied || !ready()) return false;
        applied = true;
        for (auto& e : entries)
            if (e.before != e.target) e.node->SetAppCulled(e.target);
        if (ready()) return true;
        restore();
        return false;
    }
    // Повернути початкові прапорці до кінця кліпу, зберігши перевірку
    // власника вузлів, поки руки відходять від голови.
    bool showCopy(bool target) {
        if (target == applied) return ready();
        if (target) return apply();
        if (!ready()) return false;
        for (auto& e : entries)
            if (e.before != e.target) e.node->SetAppCulled(e.before);
        applied = false;
        return ready();
    }
    void restore(bool stillOwned = true) {
        if (applied && stillOwned) {
            for (auto& e : entries)
                if (e.before != e.target && matches(e, e.target)) e.node->SetAppCulled(e.before);
        }
        applied = false;
        entries.clear();
    }
};

// Видимість голови й шолома завжди перемикається за однією ознакою.
// Першим відкриваємо те, що має залишитися видимим на персонажі.
template<class Ptr>
bool handoff(Visibility<Ptr>& face, Visibility<Ptr>& helmet, bool inHands) {
    if (!face.ready() || !helmet.ready()) return false;
    if (inHands) return face.showCopy(true) && helmet.showCopy(true);
    return helmet.showCopy(false) && face.showCopy(false);
}

// Під час тимчасової дії оригінал і копія можуть бути приховані
// одночасно. Обличчя лишається відкритим аж до справжнього надягання.
template<class Ptr>
bool display(Visibility<Ptr>& face, Visibility<Ptr>& original, Visibility<Ptr>& copy,
             bool offHead, bool parked) {
    if (!copy.ready() || (parked && !offHead)) return false;
    // У першій особі камера може сама керувати видимістю голови.
    // При паузі прибираємо лише нашу копію, не торкаємося решти вузлів.
    if (parked) return copy.showCopy(false);
    if (offHead)
        return handoff(face,original,true) && copy.showCopy(true);
    return copy.showCopy(false) && handoff(face,original,false);
}
} // namespace helmets::probe
