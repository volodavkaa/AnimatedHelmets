#include "../src/Places.h"
#include "../src/Controller.h"
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using namespace helmets;

struct Node {
    std::uint32_t id{};
    Node* parentLoc{};
    PlaceTags tags{};
    std::uint32_t GetFormID() const { return id; }
};
static Place location(const Node* node, bool interior, unsigned cell=0) {
    return classify(node,interior,[](const Node& n){return n.tags;},cell);
}

// Кожен рядок відтворює ланцюжок LCTN з локального Skyrim.esm.
static int replay() {
    bool interior;
    unsigned cell, length;
    while (std::cin>>interior>>cell>>length) {
        if (length>32) return 2;
        std::vector<Node> nodes(length);
        for (unsigned i=0; i<length; ++i) {
            unsigned count;
            if (!(std::cin>>nodes[i].id>>count)) return 3;
            if (i) nodes[i-1].parentLoc=&nodes[i];
            while (count--) {
                std::string tag;
                if (!(std::cin>>tag)) return 4;
                nodes[i].tags.add(tag);
            }
        }
        const auto p=location(length ? nodes.data() : nullptr,interior,cell);
        Visits route;
        route.arrive(p,true,true,{});
        const bool wear=route.arrive({},true,true,{})==Motion::putOn;
        std::cout<<p.location<<' '<<wear<<'\n';
    }
    return 0;
}

int main(int argc, char**) {
    if (argc>1) return replay();
    Node city{1}, street{2,&city}, inn{3,&city}, cave{4,&city}, unknown{5,&city};
    city.tags.add("LocTypeCity");
    inn.tags.add("LocTypeInn");
    cave.tags.add("LocTypeHouse");
    cave.tags.add("LocTypeDungeon");
    const auto town=location(&city,false), room=location(&inn,true);
    assert(town.location==1 && room.location==3);
    assert(location(&street,false)==town);
    assert(!location(&unknown,true).location && !location(nullptr,true).location);
    assert(!location(&cave,true).location && !location(&cave,false).location);
    inn.parentLoc=&cave;
    assert(!location(&inn,true).location);
    city.parentLoc=&street;
    assert(!location(&city,false).location);
    Visits v;
    auto enter=[&](Place here, bool allow) {
        return v.arrive(here,allow,false,{})==Motion::remove;
    };
    v.changed(false,0);
    assert(v.take(false,450) && !enter(town,true)); // завантаження
    assert(!enter(town,true));
    assert(!enter({},true));
    v.changed(false,500);
    v.changed(false,700);
    assert(!v.take(false,950));
    assert(!v.take(true,1150)); // меню
    assert(!v.take(false,1599) && v.take(false,1600));
    assert(enter(town,true));
    assert(!v.take(false,2000));
    for (int i=0;i<100;++i) assert(!enter(town,true));
    assert(enter(room,true) && !enter(room,true));
    v.changed(false,2000);
    v.veto(); // H або подія бою до початку жесту
    v.changed(false,2100);
    assert(v.take(false,2550) && !enter(town,true));
    assert(!enter(town,true));
    v.changed(true,3000);
    assert(v.take(false,3450) && !enter(room,true));
    for (auto context : {Context::camera,Context::hands,Context::menu,Context::dialogue,
                         Context::forced,Context::mount,Context::swimming,Context::airborne}) {
        assert(!enter({},true));
        assert(!enter(town,Activity{context}.canTap()));
        assert(!enter(town,true));
    }
    const Activity inCombat{Context::free,true};
    assert(!enter(room,inCombat.canTap()) && !enter(room,true));
    assert(enter(town,true));
    v.changed(false,5000);
    v.reset();
    assert(!enter(room,true));
    unsigned scheduled=0;
    for (unsigned i=0;i<1000000;++i) if (v.ready()) ++scheduled;
    assert(!scheduled);
    std::cout<<"PASS visits: 100 same-zone events, H, combat, load, menu, duplicate, safety, 1000000 idle checks -> 0 tasks\n";
    for (unsigned mask=0;mask<32;++mask) {
        const Options o{bool(mask&1),bool(mask&2),bool(mask&4),bool(mask&8),bool(mask&16)};
        Visits walk;
        assert(walk.arrive({},true,false,o)==Motion::none);
        assert(walk.arrive(town,true,false,o)==(o.town ? Motion::remove : Motion::none));
        assert(walk.arrive(room,true,false,o)==(o.indoor ? Motion::remove : Motion::none));
        assert(walk.arrive(town,true,true,o)==Motion::none);
        assert(walk.arrive(town,true,true,o)==Motion::none);
        assert(walk.arrive({},true,true,o)==(o.wilderness ? Motion::putOn : Motion::none));
        assert(walk.arrive({},true,true,o)==Motion::none);
        assert(walk.arrive(room,true,true,o)==Motion::none);
        assert(walk.arrive({},true,true,o)==(o.wilderness ? Motion::putOn : Motion::none));
        assert(walk.arrive(town,true,true,o)==Motion::none);
        assert(walk.arrive({0,true,false},true,true,o)==Motion::none);
        assert(walk.arrive({99,true,false},true,true,o)==Motion::none);
        assert(walk.arrive({},true,true,o)==Motion::none); // окремий будинок поза містом
        assert(walk.arrive(town,true,true,o)==Motion::none);
        walk.changed(false,1000);
        walk.veto();
        assert(walk.take(false,1500) && walk.arrive({},true,true,o)==Motion::none);
        assert(walk.arrive(town,true,true,o)==Motion::none);
        assert(walk.arrive({},false,true,o)==Motion::none);
        const Activity fight{Context::free,true}, draw{Context::hands}, both{Context::hands,true};
        assert(fight.decide(Motion::none,false,o)==(o.combat ? Action::putOn : Action::advance));
        assert(draw.decide(Motion::none,false,o)==(o.draw ? Action::finish : Action::park));
        assert(both.decide(Motion::none,false,o)==(o.draw || o.combat ? Action::finish : Action::park));
        assert(draw.decide(Motion::putOn,false,o)==(o.draw ? Action::finish : Action::park));
    }
    assert(Options::key(-1)==35 && Options::key(1)==35 && Options::key(256)==35);
    assert(Options::key(42.5f)==35 && Options::key(47)==47);
    assert(Options::flag(-1,true) && !Options::flag(-1,false) && Options::flag(1,false));
    std::cout<<"PASS 32 MCM combinations, wilderness, indoor, H veto, combat, key defaults\n";
}
