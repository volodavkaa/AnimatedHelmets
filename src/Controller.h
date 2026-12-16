#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <optional>

namespace helmets {

// Одна пара ключів діє в межах поточного сеансу. Заміна навіть на
// такий самий ARMO змінює wear. Нова сцена або матеріал змінює scene.
struct Binding {
    std::uint64_t wear{}, scene{};
    bool operator==(const Binding&) const = default;
};

enum class Model { unavailable, world, frozen };
struct Fit {
    bool isolated{}, faceReady{}, gripFits{};
    bool matchingWorld{}, canFreeze{};
    constexpr Model select() const {
        if (!isolated || !faceReady || !gripFits) return Model::unavailable;
        if (matchingWorld) return Model::world;
        return canFreeze ? Model::frozen : Model::unavailable;
    }
};

enum class Pose { head, arm };
enum class Motion { none, remove, putOn };
enum class Key { none, down, up };
enum class Result { idle, blocked, started, advanced, complete, suspended, restored, cancelled };

// Тут описуються дії поверх уже розпочатого носіння. Дозвіл почати
// новий жест через H навмисно вужчий, ніж дозвіл тримати шолом.
enum class Context { free, menu, dialogue, airborne, camera, hands, mount, swimming,
    furniture, controls, forced, dead, unloaded };
enum class Action { advance, pause, park, putOn, finish, reset };

struct Options {
    bool town{true}, indoor{true}, wilderness{true}, combat{true}, draw{true};
    static constexpr bool flag(float value, bool fallback=true) {
        return value==0.f ? false : value==1.f ? true : fallback;
    }
    static constexpr unsigned key(float value) {
        return value>=2.f && value<=255.f && static_cast<unsigned>(value)==value ?
            static_cast<unsigned>(value) : 35u;
    }
};

// Подія може випередити IsInCombat() або прийти під час паузи.
// Молодший біт належить тільки поточному носінню шолома.
class CombatWatch {
    std::atomic_uint64_t state{};
public:
    void begin(std::uint64_t generation) { state.store(generation << 1); }
    void clear() { state.store(0); }
    std::uint64_t ticket() const { return state.load(); }
    bool pending() const { return (ticket() & 1) != 0; }
    void dismiss() { state.fetch_and(~std::uint64_t{1}); }
    void notify(std::uint64_t token, bool entering, bool actorIsPlayer, bool targetIsPlayer) {
        if (!token || (token & 1) || !entering || (!actorIsPlayer && !targetIsPlayer)) return;
        state.compare_exchange_strong(token, token | 1);
    }
};

struct Activity {
    Context context{Context::free};
    bool combat{};
    constexpr bool canTap() const { return context==Context::free && !combat; }
    constexpr Action decide(Motion motion, bool parked, Options options={}) const {
        if (context==Context::unloaded || context==Context::dead) return Action::reset;
        if (context==Context::menu) return Action::pause;
        // Діставання саме по собі повертає оригінал на голову. Руки одразу вільні.
        if (context==Context::hands && options.draw) return Action::finish;
        if (combat && options.combat) {
            // Рука вже зайнята або немає безпечної вихідної пози.
            if (context!=Context::free || parked || motion==Motion::remove) return Action::finish;
            return motion==Motion::putOn ? Action::advance : Action::putOn;
        }
        if (context==Context::free || context==Context::dialogue || context==Context::airborne)
            return Action::advance;
        return Action::park;
    }
};

constexpr bool changesHelmet(std::uint32_t tracked, std::uint32_t eventItem) {
    return !tracked || tracked==eventItem;
}

// Кадри вихідної сцени Elbow, а не лічильник кадрів Skyrim.
struct Sample {
    std::uint64_t play{};
    Motion motion{};
    double frame{};
    bool aligned{}; // Підтверджений збіг у позі контакту або посадки.
    bool lost{};
};

struct Tick {
    Binding id;
    Fit fit;
    bool allowed{};       // Гравець і руки доступні, немає чужого керування.
    bool thirdPerson{};
    bool paused{};
    bool carryActive{};   // Підтвердження пози від графа за попередній крок.
    std::uint32_t elapsedMs{};
    Key key{};
    std::optional<Sample> sample;
    bool autoWear{};
    bool autoRemove{};
};

// Одне джерело видимості. Штатний вигляд означає відпустити власну
// зміну видимості, зокрема коли інший мод уже сховав оригінал.
struct View {
    Model rigid{Model::unavailable};
    double armWeight{};   // 0 — ліва кисть, 1 — передпліччя.
    double frame{};
    // Частка реальної пози під рукою у початкових кадрах надягання.
    double fromHold{};
};

class Controller {
    Binding bound_{};
    Model model_{};
    Pose pose_{};
    Motion motion_{};
    std::optional<Binding> down_;
    std::uint64_t play_{}, stalledMs_{}, heldMs_{};
    double frame_{};
    bool suspended_{};

    static double blend(double x) {
        if (x <= 0) return 0;
        if (x >= 1) return 1;
        return x * x * (3 - 2 * x);
    }

    View view() const {
        if (motion_ == Motion::none)
            return pose_ == Pose::arm ? View{model_, 1, 98} : View{};
        if (frame_ < 29 || frame_ >= 177) return {Model::unavailable, 0, frame_};
        const double support = motion_ == Motion::remove ?
            blend((frame_ - 68) / 22) : blend((135 - frame_) / 22);
        const double carry = motion_ == Motion::putOn ? blend((113 - frame_) / 7) : 0;
        return {model_, support, frame_, carry};
    }

    template<class Port>
    Result cancel(Port& port) {
        if (motion_ != Motion::none || pose_ == Pose::arm) port.release();
        bound_ = {};
        model_ = Model::unavailable;
        pose_ = Pose::head;
        motion_ = Motion::none;
        down_.reset();
        suspended_ = false;
        return Result::cancelled;
    }

public:
    Pose settled() const { return pose_; }
    Motion motion() const { return motion_; }
    View currentView() const { return view(); }

    // При зайнятих руках запам'ятовуємо сторону фактичної підміни.
    // Повернення з паузи не повинно догравати старе натискання H.
    bool park(Binding id) {
        if (bound_!=id || view().rigid==Model::unavailable) return false;
        down_.reset();
        motion_=Motion::none;
        pose_=Pose::arm;
        frame_=98;
        return true;
    }

    // Перехід між збереженнями розриває і старий ввід, і старий сеанс.
    // play_ лишається монотонним, тому запізнілі сигнали не збігаються.
    template<class Port>
    void reset(Port& port) { cancel(port); }

    template<class Port>
    Result tick(const Tick& t, Port& port) {
        const bool active = motion_ != Motion::none || pose_ == Pose::arm;
        if (!t.allowed || !t.id.wear || ((active || suspended_) && t.id.wear != bound_.wear)) {
            down_.reset();
            return active || suspended_ ? cancel(port) : Result::blocked;
        }
        if (!t.thirdPerson || !t.id.scene || (active && bound_.scene != t.id.scene)) {
            down_.reset();
            if (!active) return Result::blocked;
            // Повертаємо тільки завершену позу того самого екземпляра.
            port.release();
            suspended_ = pose_ == Pose::arm;
            motion_ = Motion::none;
            pose_ = Pose::head;
            return Result::suspended;
        }
        if (t.paused) {
            down_.reset();
            return Result::idle;
        }
        const auto model = t.fit.select();
        if (model == Model::unavailable || (active && model != model_)) {
            down_.reset();
            return active || suspended_ ? cancel(port) : Result::blocked;
        }
        if (suspended_) {
            suspended_ = false;
            bound_ = t.id;
            model_ = model;
            pose_ = Pose::arm;
            if (!port.hold(bound_, view())) return cancel(port);
            return Result::restored;
        }
        if (motion_ != Motion::none) {
            // Ввід під час жесту відкидається, навіть на останньому кадрі.
            const auto& s = t.sample;
            stalledMs_ += t.elapsedMs;
            if (!s || s->play != play_ || s->motion != motion_)
                return stalledMs_ >= 750 ? cancel(port) : Result::idle;
            const bool off = motion_ == Motion::remove;
            const double end = off ? 98 : 207;
            if (s->lost || !std::isfinite(s->frame) || s->frame < (off ? 1 : 106) ||
                s->frame > end || s->frame < frame_) return cancel(port);
            if (s->frame == frame_)
                return stalledMs_ >= 750 ? cancel(port) : Result::idle;
            stalledMs_ = 0;
            // Перетин межі працює й при дробовому семплюванні. Пропуск
            // усього вікна контакту не дозволяє підмінити шолом у повітрі.
            const double swap = off ? 29 : 177;
            if (frame_ < swap && s->frame >= swap &&
                (!s->aligned || s->frame >= swap + 3)) return cancel(port);
            frame_ = s->frame;
            if (!port.present(bound_, view())) return cancel(port);
            if (frame_ < end) return Result::advanced;
            if (off) {
                if (!port.hold(bound_, view())) return cancel(port);
                pose_ = Pose::arm;
            } else {
                port.release();
                pose_ = Pose::head;
            }
            motion_ = Motion::none;
            return Result::complete;
        }
        if (pose_ == Pose::arm && !t.carryActive) return cancel(port);
        if (t.autoWear || t.autoRemove) {
            down_.reset();
            if (t.autoWear && (t.autoRemove || pose_!=Pose::arm || bound_!=t.id)) return Result::blocked;
            if (t.autoRemove && pose_!=Pose::head) return Result::blocked;
        } else {
            if (down_ && *down_ != t.id) down_.reset();
            if (down_) heldMs_ += t.elapsedMs;
            if (t.key == Key::down && !down_) {
                down_ = t.id;
                heldMs_ = 0;
            }
            if (t.key != Key::up || !down_) return Result::idle;
            down_.reset();
            if (heldMs_ >= 400) return Result::blocked; // Утримання зарезервовано для пояса.
        }
        bound_ = t.id;
        model_ = model;
        motion_ = pose_ == Pose::head ? Motion::remove : Motion::putOn;
        frame_ = motion_ == Motion::remove ? 1 : 106;
        stalledMs_ = 0;
        if (!port.start(bound_, motion_, ++play_)) return cancel(port);
        return Result::started;
    }
};
} // namespace helmets
