#include "../src/Controller.h"
#include <cassert>
#include <algorithm>
#include <cstdio>
#include <limits>

using namespace helmets;

struct FakeGraph {
    View shown{};
    Binding id{};
    Motion clip{};
    std::uint64_t play{};
    int starts{}, releases{}, holds{};
    bool startOk{true}, showOk{true}, holdOk{true};
    bool start(Binding item, Motion direction, std::uint64_t token) {
        ++starts;
        id = item; clip = direction; play = token;
        return startOk;
    }
    bool present(Binding item, View target) {
        assert(item == id && target.armWeight >= 0 && target.armWeight <= 1);
        shown = target;
        return showOk;
    }
    bool hold(Binding item, View target) {
        ++holds;
        assert(target.armWeight == 1 && target.rigid != Model::unavailable);
        id = item; shown = target; clip = Motion::none;
        return holdOk;
    }
    void release() {
        ++releases;
        clip = Motion::none; shown = {};
    }
};

struct Trial {
    Controller player;
    FakeGraph port;
    Tick t{{12, 1}, {true, true, true, true, true}, true, true, false, true, 16, Key::none, {}};
    Result step(Key key = Key::none, std::optional<Sample> sample = {}) {
        t.key = key; t.sample = sample;
        return player.tick(t, port);
    }
    Result at(double f, bool aligned = true, Key key = Key::none) {
        return step(key, Sample{port.play, port.clip, f, aligned, false});
    }
    Result tap() {
        step(Key::down);
        return step(Key::up);
    }
    void begin() {
        assert(tap() == Result::started);
        assert(port.shown.rigid == Model::unavailable);
    }
    void carry() {
        begin();
        assert(at(29) == Result::advanced);
        assert(at(98) == Result::complete);
        assert(player.settled() == Pose::arm);
    }
    void clean() const {
        assert(player.motion() == Motion::none && player.settled() == Pose::head);
        assert(port.shown.rigid == Model::unavailable);
    }
};

void cycle(int fps, double speed, bool ground) {
    Trial a;
    a.t.fit.matchingWorld = ground;
    a.t.elapsedMs = 1000 / fps;
    const Model chosen = ground ? Model::world : Model::frozen;
    const double increment = 30.0 * speed / fps;
    for (bool off : {true, false}) {
        assert(a.tap() == Result::started);
        const double end = off ? 98 : 207;
        double f = off ? 1 : 106;
        int i = 0;
        while (f < end) {
            f = std::min(f + increment, end);
            const bool aligned = (f >= 29 && f < 32) || (f >= 177 && f < 180);
            auto result = a.at(f, aligned, (++i % 2 || f == end) ? Key::down : Key::up);
            assert(result == (f == end ? Result::complete : Result::advanced));
            assert(a.port.shown.rigid == (f >= 29 && f < 177 ? chosen : Model::unavailable));
            if (f < end) assert(a.player.settled() == (off ? Pose::head : Pose::arm));
        }
        assert(a.step(Key::up) == Result::idle);
        if (off) {
            assert(a.player.settled() == Pose::arm && a.port.holds == 1);
            a.t.elapsedMs = 60000;
            assert(a.step() == Result::idle && a.port.shown.armWeight == 1);
            a.t.elapsedMs = 1000 / fps;
        }
    }
    a.clean();
    assert(a.port.starts == 2 && a.port.releases == 1);
}

void activities() {
    static_assert(!changesHelmet(123,456) && changesHelmet(123,123) && changesHelmet(0,456));
    const Activity free{}, combat{Context::free,true};
    assert(free.canTap() && !combat.canTap());
    for (const Context c : {Context::dialogue, Context::airborne}) {
        Activity interaction{c};
        assert(!interaction.canTap());
        for (const Motion m : {Motion::none,Motion::remove,Motion::putOn})
            assert(interaction.decide(m,false)==Action::advance);
    }
    for (const Context c : {Context::camera,Context::mount,Context::swimming,
                            Context::furniture,Context::controls,Context::forced}) {
        Activity outside{c}, danger{c,true};
        assert(!outside.canTap() && outside.decide(Motion::none,false)==Action::park);
        assert(danger.decide(Motion::none,false)==Action::finish);
        assert(danger.decide(Motion::putOn,false)==Action::finish);
        Trial a; a.carry();
        assert(!a.player.park({a.t.id.wear+1,a.t.id.scene}));
        for (int i=0;i<100;++i) {
            assert(a.player.park(a.t.id));
            assert(a.player.motion()==Motion::none && a.player.settled()==Pose::arm);
            assert(a.player.currentView().frame==98);
            assert(free.decide(a.player.motion(),true)==Action::advance);
            assert(a.step()==Result::idle);
        }
        assert(a.port.starts==1 && a.port.releases==0);
        assert(a.tap()==Result::started && a.port.clip==Motion::putOn);
        a.at(177); assert(a.at(207)==Result::complete); a.clean();
    }
    for (const Context c : {Context::dead,Context::unloaded}) {
        const Activity stop{c};
        assert(stop.decide(Motion::none,false)==Action::reset);
    }
    {
        Trial a; a.begin(); a.at(20);
        assert(!a.player.park(a.t.id)); // до підміни шолом на голові
        a.at(29); a.at(60);
        assert(a.player.park(a.t.id) && a.player.currentView().frame==98);
        assert(a.tap()==Result::started);
        a.at(165);
        assert(a.player.park(a.t.id) && a.player.currentView().frame==98);
        assert(a.tap()==Result::started); a.at(177);
        assert(!a.player.park(a.t.id)); // після посадки копія вже прихована
        assert(a.at(207)==Result::complete); a.clean();
    }
    {
        Trial a; a.carry();
        assert(combat.decide(Motion::none,true)==Action::finish);
        assert(combat.decide(Motion::remove,false)==Action::finish);
        assert(combat.decide(a.player.motion(),false)==Action::putOn);
        a.t.autoWear=true;
        assert(a.step()==Result::started && a.port.clip==Motion::putOn);
        a.t.autoWear=false;
        assert(combat.decide(a.player.motion(),false)==Action::advance);
        assert(a.at(124)==Result::advanced);
        const Activity menu{Context::menu,true};
        assert(menu.decide(a.player.motion(),false)==Action::pause);
        a.t.paused=true; a.t.elapsedMs=9000;
        assert(a.at(177)==Result::idle && a.player.currentView().frame==124);
        a.t.paused=false; a.t.elapsedMs=15;
        a.at(177); assert(a.at(207)==Result::complete);
        a.clean();
        a.t.autoWear=true;
        assert(a.step()==Result::blocked && a.port.starts==2);
        a.t.autoWear=false;
        assert(a.step()==Result::idle && a.port.starts==2);
    }
    std::puts("PASS actions: menus, dialogue, jump, park x600, camera, unrelated items, combat, manual return");
    for (bool parked : {false,true}) {
        for (bool fighting : {false,true}) {
            Trial a; a.carry();
            if (parked) assert(a.player.park(a.t.id));
            const Activity draw{Context::hands,fighting};
            assert(!draw.canTap());
            for (const Motion m : {Motion::none,Motion::remove,Motion::putOn})
                assert(draw.decide(m,parked)==Action::finish);
            a.player.reset(a.port);
            a.clean();
            assert(a.port.releases==1 && a.port.starts==1);
            for (int i=0;i<100;++i) assert(a.step()==Result::idle);
            a.clean(); // Після повернення до спокою копія не відновлюється.
            assert(a.tap()==Result::started && a.port.clip==Motion::remove);
        }
    }
    CombatWatch watch;
    watch.begin(1);
    auto old=watch.ticket();
    watch.notify(old,true,false,false); // Бій між NPC.
    watch.notify(old,false,false,true); // Пошук або кінець бою.
    assert(!watch.pending());
    watch.clear();
    watch.notify(old,true,false,true);
    assert(!watch.pending());
    for (bool attacker : {false,true}) {
        Trial a; a.carry();
        watch.begin(attacker ? 3 : 2);
        watch.notify(old,true,true,false);
        assert(!watch.pending());
        old=watch.ticket();
        watch.notify(old,true,attacker,!attacker);
        watch.notify(old,true,attacker,!attacker);
        assert(watch.pending());
        const Activity menu{Context::menu,watch.pending()};
        assert(menu.decide(Motion::none,false)==Action::pause);
        const Activity incoming{Context::free,watch.pending()};
        assert(incoming.decide(a.player.motion(),false)==Action::putOn);
        a.t.autoWear=true;
        assert(a.step()==Result::started && a.port.clip==Motion::putOn);
        a.t.autoWear=false;
        assert(a.at(126)==Result::advanced);
        assert(incoming.decide(a.player.motion(),false)==Action::advance);
        const Activity draw{Context::hands,watch.pending()};
        assert(draw.decide(a.player.motion(),false)==Action::finish);
        a.player.reset(a.port);
        watch.clear();
        a.clean();
        assert(a.port.starts==2 && a.port.releases==1 && !watch.pending());
    }
    std::puts("PASS draw, hidden copy, no resume, player combat events, NPC filters, stale events, interrupted putOn");
}

int main() {
    {
        Trial a;
        a.t.autoRemove=true;
        assert(a.step()==Result::started && a.port.clip==Motion::remove);
        a.t.autoRemove=false;
        assert(a.at(29)==Result::advanced);
        assert(a.at(98)==Result::complete && a.player.settled()==Pose::arm);
        a.t.autoRemove=true;
        assert(a.step()==Result::blocked && a.port.starts==1);
        a.t.autoRemove=false;
        assert(a.tap()==Result::started && a.port.clip==Motion::putOn);
        a.at(177); assert(a.at(207)==Result::complete); a.clean();
        a.t.autoRemove=a.t.autoWear=true;
        assert(a.step()==Result::blocked && a.port.starts==2);
        a.t.autoWear=false;
        a.t.fit.isolated=false;
        assert(a.step()==Result::blocked && a.port.starts==2);
        a.clean();
        std::puts("PASS auto remove, no toggle from arm, H return, conflicting inputs, no valid helmet");
    }
    activities();
    int runs = 0;
    for (int fps : {24, 30, 40, 60, 120})
        for (double speed : {0.5, 1.0, 1.5})
            for (bool world : {false, true}) {
                cycle(fps, speed, world);
                ++runs;
            }
    for (Fit bad : {Fit{false,true,true,true,true}, Fit{true,false,true,true,true},
                    Fit{true,true,false,true,true}, Fit{true,true,true,false,false}}) {
        Trial a; a.t.fit = bad;
        assert(a.tap() == Result::blocked && !a.port.starts);
    }
    {
        Trial a;
        a.step(Key::down); a.t.elapsedMs = 400;
        assert(a.step(Key::up) == Result::blocked);
        a.step(Key::down); ++a.t.id.wear;
        assert(a.step(Key::up) == Result::idle && !a.port.starts);
        a.t.elapsedMs = 399; a.begin();
        a.t.paused = true; a.t.elapsedMs = 10000;
        assert(a.at(29) == Result::idle && a.port.shown.rigid == Model::unavailable);
        a.t.paused = false; a.t.elapsedMs = 25;
        assert(a.at(29) == Result::advanced);
        a.t.elapsedMs = 749;
        assert(a.at(29) == Result::idle);
        a.t.elapsedMs = 1;
        assert(a.step() == Result::cancelled); a.clean();
    }
    for (double f : {32.0, 74.0, 29.5, std::numeric_limits<double>::quiet_NaN()}) {
        Trial a; a.begin();
        assert(a.at(f, f != 29.5) == Result::cancelled); a.clean();
    }
    {
        Trial a; a.carry(); a.tap(); a.at(173);
        assert(a.port.shown.rigid == Model::world);
        assert(a.at(177, false) == Result::cancelled); a.clean();
    }
    {
        Trial a; a.begin(); a.at(29);
        assert(a.at(28) == Result::cancelled); a.clean();
        const auto old = a.port.play;
        a.begin();
        assert(a.step(Key::none, Sample{old, Motion::remove, 29, true, false}) == Result::idle);
        assert(a.step(Key::none, Sample{a.port.play, Motion::putOn, 177, true, false}) == Result::idle);
        assert(a.port.shown.rigid == Model::unavailable);
        assert(a.step(Key::none, Sample{a.port.play, Motion::remove, 40, true, true}) == Result::cancelled);
        a.clean();
    }
    {
        Trial a; a.carry();
        a.t.id.scene = 0;
        assert(a.step() == Result::suspended);
        assert(a.step() == Result::blocked);
        a.t.id.scene = 2;
        assert(a.step() == Result::restored);
        assert(a.tap() == Result::started);
        a.at(106.5);
        assert(a.port.shown.fromHold > 0.98);
        a.at(109.5);
        assert(a.port.shown.fromHold == 0.5 && a.port.shown.armWeight == 1);
        a.at(113);
        assert(a.port.shown.fromHold == 0 && a.port.shown.armWeight == 1);
        a.at(135);
        assert(a.port.shown.fromHold == 0 && a.port.shown.armWeight == 0);
        assert(a.at(181) == Result::cancelled); a.clean();
    }
    {
        Trial a; a.carry(); a.tap(); a.at(150);
        a.t.thirdPerson = false;
        assert(a.step() == Result::suspended); a.clean();
        a.step(); a.t.thirdPerson = true;
        ++a.t.id.scene;
        assert(a.step() == Result::restored);
        assert(a.port.holds == 2 && a.port.starts == 2);
        a.t.thirdPerson = false; a.step(); ++a.t.id.wear; a.t.thirdPerson = true;
        assert(a.step() == Result::cancelled); a.clean();
    }
    {
        Trial a; a.begin(); a.at(29); ++a.t.id.scene;
        assert(a.step() == Result::suspended); a.clean();
        assert(a.step() == Result::idle && a.port.releases == 1);
        a.carry(); a.t.carryActive = false;
        assert(a.step() == Result::cancelled); a.clean();
    }
    for (int mode = 0; mode < 4; ++mode) {
        Trial a; a.begin(); a.at(29); a.at(65);
        if (mode == 0) ++a.t.id.wear;
        if (mode == 1) a.t.allowed = false;
        if (mode == 2) a.t.fit.faceReady = false;
        if (mode == 3) a.t.fit.matchingWorld = false;
        assert(a.at(98) == Result::cancelled); a.clean();
        a.step(); assert(a.port.releases == 1);
    }
    {
        Trial a;
        a.port.startOk = false;
        assert(a.tap() == Result::cancelled); a.clean();
        a.port.startOk = true; a.begin(); a.port.showOk = false;
        assert(a.at(29) == Result::cancelled); a.clean();
        a.port.showOk = true; a.begin(); a.at(29); a.port.holdOk = false;
        assert(a.at(98) == Result::cancelled); a.clean();
        a.port.holdOk = true; a.carry(); a.player.reset(a.port); a.clean();
        a.step(); assert(a.port.holds == 2);
    }
    std::printf("PASS: %d complete cycles, fit, hotkey, pause, stale clips, contact, camera, replacement, rollback\n", runs);
}
