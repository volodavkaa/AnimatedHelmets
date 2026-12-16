#include "../src/Elbow.h"
#include "../src/Probe.h"
#include "../src/SpinePass.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <limits>
#include <thread>

using namespace helmets;
namespace e = helmets::elbow;

struct Mat {
    e::Matrix entry{{1,0,0},{0,1,0},{0,0,1}};
    bool operator==(const Mat&) const = default;
};

struct Node {
    Node* parent{};
    bool hidden{};
    struct { Mat rotate; } local{};
    bool GetAppCulled() const { return hidden; }
    void SetAppCulled(bool value) { hidden=value; }
};
struct Ref {
    Node* ptr;
    Node* get() const { return ptr; }
    Node* operator->() const { return ptr; }
    explicit operator bool() const { return ptr!=nullptr; }
};

namespace walking {
using Address=std::uintptr_t;
struct Spine { Address table{}; };
struct Data { unsigned calls{}, slot{}, arg{}; };
struct Model {
    std::array<e::DrivenJoint<Ref,Mat>,e::count> joints{};
    e::Coverage stats{};
    unsigned sample{};
    void beforeWorld(Spine&) { stats.check(joints,sample); }
};
using Pass=probe::SpinePass<Spine,Data,Model>;

template<unsigned I>
void downward(Spine*, Data& d, std::uint32_t arg) {
    ++d.calls; d.slot=I; d.arg=arg;
}
void bounds(Spine*, Data& d) { ++d.calls; d.slot=3; }
void step(Spine& spine, Data& data, unsigned mode) {
    const auto* v=reinterpret_cast<const Address*>(spine.table);
    const auto calls=data.calls;
    if (mode==3) reinterpret_cast<decltype(&bounds)>(v[0x31])(&spine,data);
    else reinterpret_cast<decltype(&downward<0>)>(v[0x2C+mode])(&spine,data,23);
    assert(data.calls==calls+1 && data.slot==mode && (mode==3 || data.arg==23));
}

void run(const e::Clip& clip) {
    static std::array<Address,0x3F> table{};
    table.fill(reinterpret_cast<Address>(&bounds));
    auto* v=table.data()+1;
    v[-1]=123;
    v[0x2C]=reinterpret_cast<Address>(&downward<0>);
    v[0x2D]=reinterpret_cast<Address>(&downward<1>);
    v[0x2E]=reinterpret_cast<Address>(&downward<2>);
    v[0x31]=reinterpret_cast<Address>(&bounds);
    const Address original=reinterpret_cast<Address>(v);
    Spine player{original}, other{original}, incompatible{original+8};
    const auto prepare=[&](Spine& node) {
        return Pass::prepare(node, original, reinterpret_cast<Address>(table.data()), sizeof(table));
    };
    assert(!prepare(incompatible));
    assert(!Pass::prepare(player,original,original,sizeof(table)));
    assert(!Pass::prepare(player,original,original-sizeof(Address),sizeof(table)-1));
    table[0]=0;
    assert(!prepare(player));
    table[0]=123;
    assert(prepare(player));
    const auto unchanged=table;
    ++v[0x2C];
    assert(!prepare(player));
    table=unchanged;
    assert(prepare(player));
    std::atomic_uint64_t revision{1};
    Model model;
    Node parent;
    std::array<Node,e::count> nodes{};
    for (unsigned k=0;k<e::count;++k) {
        nodes[k].parent=&parent;
        model.joints[k].node={&nodes[k]};
        model.joints[k].parent={&parent};
    }
    assert(!Pass::attach(incompatible,model,revision,1));
    assert(!Pass::attach(player,model,revision,2));
    assert(Pass::attach(player,model,revision,1));
    assert(!Pass::attach(other,model,revision,1));
    assert(player.table!=original && other.table==original && table==unchanged);
    assert(reinterpret_cast<Address*>(player.table)[-1]==123);
    Data data;
    unsigned held=0;
    // 920 кроків як в останньому циклі з журналу 0.2.2. На кожному
    // кроці хода відновлює звичайні обертання обох рук перед обходом.
    for (unsigned i=1;i<=920;++i) {
        const double f=i<=146 ? 13.+(i-1)*85./145. : i<=768 ? 98. : 120.+(i-769)*75./151.;
        const bool carry=f==98;
        if (carry) ++held;
        model.sample=i;
        std::array<Mat,e::count> expected{};
        const e::Cursor cursor(clip,f);
        for (unsigned k=0;k<e::count;++k) {
            auto& joint=model.joints[k];
            joint.apply(cursor.joint(k),e::weight(f,e::bones[k].left));
            Mat gait;
            e::write(gait.entry,e::Cursor(clip,double(i%11+1)).joint(k));
            expected[k]=joint.owned ? nodes[k].local.rotate : gait;
            nodes[k].local.rotate=gait;
        }
        {
            Pass::ManualUpdate manual(data);
            step(player,data,i%4);
        }
        step(other,data,i%4);
        assert(model.stats.covered==i-1);
        if (i%90==0) {
            std::thread worker([&]{step(player,data,i%4);});
            worker.join();
        } else step(player,data,i%4);
        step(player,data,(i+1)%4);
        for (unsigned k=0;k<e::count;++k) assert(nodes[k].local.rotate==expected[k]);
        assert(model.stats.passes==2*i && model.stats.covered==i);
        assert(model.stats.corrected==i && model.stats.carryFixes==held);
    }
    {
        auto busy=Pass::lockPose();
        std::thread worker([&]{step(player,data,0);});
        worker.join();
        assert(model.stats.passes==1840);
    }
    ++revision;
    step(player,data,1);
    assert(model.stats.passes==1840);
    Pass::detach(model);
    assert(player.table==original && table==unchanged);
    assert(Pass::attach(player,model,revision,2));
    player.table=incompatible.table;
    Pass::detach(model);
    assert(player.table==incompatible.table);
    std::printf("PASS walking: 920 samples, 1840 passes, %u carry steps, 4 callbacks, scoped restore\n",held);
}
}

void checkPose(const e::Clip& clip) {
    Node parent, other, bone{&parent};
    e::DrivenJoint<Ref,Mat> joint{{&bone},{&parent}};
    for (unsigned k=0; k<e::count; ++k) {
        const auto drive=[&](int frame) {
            const auto q=e::Cursor(clip,frame).joint(k);
            joint.apply(q,e::weight(frame,e::bones[k].left));
        };
        // На відео 30 FPS поза спокою з'являється на 4 і 5 кадрів.
        // У тесті відтворюємо таке саме перезаписування після кроку DLL.
        for (const auto& [first, length] : {std::pair{29,4},std::pair{145,5}}) {
            for (int i=0; i<length; ++i) {
                drive(first+i);
                const auto expected=bone.local.rotate;
                assert(!joint.maintain());
                e::write(bone.local.rotate.entry,e::Cursor(clip,1+i).joint(k));
                const auto game=bone.local.rotate;
                assert(joint.maintain()==(expected!=game));
                assert(bone.local.rotate==expected && !joint.maintain());
                joint.restore();
                assert(bone.local.rotate==game);
            }
        }
        drive(98);
        const auto hold=bone.local.rotate;
        bone.local.rotate=Mat{};
        const auto changed=joint.maintain();
        assert(changed==(e::bones[k].left && hold!=Mat{}));
        assert(bone.local.rotate==(e::bones[k].left ? hold : Mat{}));
        joint.restore();
        drive(47);
        bone.parent=&other;
        bone.local.rotate=Mat{};
        assert(!joint.maintain());
        joint.restore();
        assert(bone.local.rotate==Mat{});
        bone.parent=&parent;
        drive(46);
        bone.local.rotate=Mat{};
        joint.restore();
        assert(bone.local.rotate==Mat{} && !joint.maintain());
    }
}

struct Harness {
    const e::Clip& data;
    e::Playback time{};
    int swaps{}, starts{}, holds{}, exits{};
    bool rigid{};
    Node root{}, face{&root,true}, hair{&face,true}, worn{&root}, copy{&root,true};
    probe::Visibility<Ref> head{}, helmet{}, prop{};

    bool start(Binding, Motion motion, std::uint64_t play) {
        if (motion==Motion::remove) {
            assert(head.plan({&face},false) && head.plan({&hair},false));
            assert(helmet.plan({&worn},true) && prop.plan({&copy},false));
        }
        ++starts;
        time.begin(motion,play);
        return true;
    }
    bool present(Binding, View view) {
        const e::Cursor cursor(data,view.frame,view.fromHold);
        if (rigid != (view.rigid == Model::world)) {
            assert(cursor.seated() && view.frame==(rigid ? 177. : 29.));
            assert(e::headWeight(view.frame)==1);
            rigid=!rigid;
            assert(probe::display(head,helmet,prop,rigid,false));
            ++swaps;
        }
        assert(face.hidden==copy.hidden && hair.hidden==copy.hidden);
        assert(worn.hidden==rigid && copy.hidden!=rigid);
        for (unsigned k=0; k<e::count; ++k) {
            const auto q=cursor.joint(k);
            e::Matrix m{};
            e::write(m,q);
            assert(std::abs(e::dot(q,e::read(m))) > .99999f);
            const auto w=e::weight(view.frame,e::bones[k].left);
            assert(w>=0 && w<=1);
            if (view.frame==98) assert(w == float(e::bones[k].left));
        }
        for (auto member : {&e::Frame::hand,&e::Frame::forearm,&e::Frame::head}) {
            const auto p=cursor.offset(member);
            assert(std::isfinite(p.x+p.y+p.z) && e::dot(p.rotation,p.rotation) > .99999f);
        }
        return true;
    }
    bool hold(Binding, View view) {
        ++holds;
        assert(view.frame==98 && !face.hidden && rigid);
        assert(probe::display(head,helmet,prop,true,true));
        assert(copy.hidden && worn.hidden && !face.hidden && !hair.hidden);
        assert(probe::display(head,helmet,prop,true,false));
        assert(!copy.hidden && worn.hidden && !face.hidden && !hair.hidden);
        return true;
    }
    void release() {
        ++exits;
        rigid=false;
        prop.restore();
        head.restore();
        helmet.restore();
        assert(!worn.hidden && copy.hidden && face.hidden && hair.hidden);
    }
};

void run(const e::Clip& clip, int fps) {
    Harness h{clip};
    Controller c;
    Tick t{};
    t.id={1,1};
    t.fit={true,true,true,true,false};
    t.allowed=t.thirdPerson=t.carryActive=true;
    const auto tap=[&]() {
        t.sample.reset();
        t.key=Key::down;
        assert(c.tick(t,h)==Result::idle);
        t.key=Key::up;
        assert(c.tick(t,h)==Result::started);
    };
    for (int leg=0; leg<2; ++leg) {
        tap();
        int frames=0;
        while (c.motion()!=Motion::none) {
            assert(++frames<=fps*4);
            t.key=frames%2 ? Key::down : Key::up;
            t.sample=h.time.advance(clip,1./fps);
            const auto r=c.tick(t,h);
            assert(r==Result::advanced || r==Result::complete);
        }
        assert(std::abs(frames/double(fps)-(leg ? 101. : 97.)/30.) < 2.01/fps);
        if (!leg) {
            t.sample.reset();
            t.key=Key::none;
            for (int i=0; i<fps*10; ++i) assert(c.tick(t,h)==Result::idle);
            assert(h.rigid && !h.face.hidden && c.settled()==Pose::arm);
        }
    }
    assert(h.swaps==2 && h.starts==2 && h.holds==1 && h.exits==1 && !h.rigid);
    tap();
    t.key=Key::none;
    for (int i=0; i<fps*2; ++i) {
        t.sample=h.time.advance(clip,1./fps);
        assert(c.tick(t,h)==Result::advanced);
    }
    assert(h.rigid && !h.face.hidden);
    t.sample=h.time.advance(clip,.8);
    assert(c.tick(t,h)==Result::cancelled && h.exits==2 && !h.rigid && h.face.hidden);
    assert(h.time.advance(clip,std::numeric_limits<double>::quiet_NaN()).lost);
}

int main() {
    for (const auto* clip : {&e::female,&e::male}) {
        checkPose(*clip);
        walking::run(*clip);
        for (int fps : {24,30,40,60,120}) run(*clip,fps);
        e::Cursor hold(*clip,98), begin(*clip,106,1);
        for (unsigned k=0; k<e::count; ++k)
            assert(std::abs(e::dot(hold.joint(k),begin.joint(k))) > .99999f);
        assert(e::weight(207,true)==0 && e::weight(1,false)==0);
    }
    std::puts("PASS pose overwrite x4/x5, 51 joints x2, free right arm, release and reparenting");
    std::puts("PASS Elbow x10, face/helmet sync, 24/30/40/60/120 FPS, 2 rigs, tap spam, carry 10s, stall and rotations");
}
