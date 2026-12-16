#include "../src/Probe.h"
#include <cassert>
#include <string>
#include <limits>
#include <cstdio>
#include <iostream>
using namespace helmets::probe;

static void models() {
    static_assert(!worldSlot(false,false,false));
    static_assert(!worldSlot(true,false,false));
    static_assert(worldSlot(false,true,true)==0u && worldSlot(true,true,true)==1u);
    static_assert(worldSlot(true,true,false)==0u && worldSlot(false,false,true)==1u);
    static_assert(modelPath("armor/foo.NiF") && modelPath("armor\\A.nif"));
    static_assert(!modelPath("") && !modelPath("test.dds") && !modelPath("../x.nif"));
    static_assert(!modelPath("C:\\temp\\bad.nif") && !modelPath("\\a.nif"));
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    GroundBounds model;
    assert(!model.fitScale(12.f));
    assert(!model.add({},14,0,5,false,false,false));
    assert(!model.add({},14,5,0,false,false,false));
    assert(!model.add({},14,5,2,true,false,false));
    assert(!model.add({},14,5,2,false,true,false));
    assert(!model.add({},14,5,2,false,false,true));
    assert(!model.add({nan,0,0},14,5,2,false,false,false));
    for (auto radius : {nan,0.f,-1.f,128.f})
        assert(!model.add({},radius,5,2,false,false,false));
    assert(model.count==0);
    assert(model.add({-2,0,3},10,500,610,false,false,false));
    assert(model.add({4,0,3},10,40,45,false,false,false));
    assert(model.count==2 && model.center()==(Point{1,0,3}) && model.radius()==13.f);
    for (auto r : {0.f, nan, -1.f, 40.f}) assert(model.fitScale(r)==1.f);
    assert(model.fitScale(14.f)==14.f/13.f);
    assert(model.add({64,0,3},9,4,1,false,false,false));
    assert(!model.fitScale(12.f));
}

// geometry.py передає шляхи з ARMO і межі деталей потрібної моделі.
// Імітується вибір запису й масштаб. Сцену гри цей тест не створює.
static int geometry() {
    std::string a,b;
    unsigned count{};
    bool female{};
    float hint{};
    if (!std::getline(std::cin,a) || !std::getline(std::cin,b) ||
        !(std::cin >> female >> count >> hint) || count>64) return 2;
    auto slot=worldSlot(female,!a.empty(),!b.empty());
    if (!slot || !modelPath(*slot ? b : a)) return 3;
    GroundBounds bounds;
    for (unsigned i=0;i<count;++i) {
        Point p;
        float r;
        unsigned vertices, triangles;
        bool skinned;
        if (!(std::cin >> p[0] >> p[1] >> p[2] >> r >> vertices >> triangles >> skinned)) return 4;
        if (!bounds.add(p,r,vertices,triangles,skinned,false,false)) return 5;
    }
    auto scale=bounds.fitScale(hint);
    if (!scale) return 6;
    std::cout << *slot << ' ' << bounds.count << ' ' << bounds.radius() << ' ' << *scale << '\n';
    return 0;
}

struct Object {
    Object* parent{};
    bool hidden{}, refuses{};
    int writes{};
    bool GetAppCulled() const { return hidden; }
    void SetAppCulled(bool x) { ++writes; if (!refuses) hidden = x; }
};
struct Ref {
    Object* item{};
    Object* get() const { return item; }
    Object* operator->() const { return item; }
    explicit operator bool() const { return item != nullptr; }
};

// Вхід від replay.py. Перевіряємо записані маски, відсутні частини
// та видимість на тестовій ієрархії. Рушій і NIF тут не завантажуються.
static int replay() {
    unsigned slotCount{}, missingCount{}, childCount{};
    bool hidden{};
    if (!(std::cin >> slotCount >> missingCount >> childCount >> hidden) ||
        slotCount > 32 || missingCount > 256 || !childCount || childCount > 512) return 2;
    unsigned clones = 0;
    for (unsigned i = 0; i < slotCount; ++i) {
        unsigned slot{}, mask{};
        bool skin{}, clone{};
        if (!(std::cin >> slot >> mask >> skin >> clone)) return 2;
        if (helmetSlot(slot, mask, skin)) {
            if (!isolated(mask)) return 3;
            if (clone) ++clones;
        }
    }
    if (clones != 1) return 4;
    for (unsigned i = 0; i < missingCount; ++i) {
        bool essential{}, model{}, extra{};
        if (!(std::cin >> essential >> model >> extra)) return 2;
        if (!allowMissingPart(essential, model, extra)) return 5;
    }
    Object root, face{&root,hidden}, helmet{&root}, copy{&root,true};
    std::vector<Object> children(childCount);
    Visibility<Ref> head, models;
    assert(head.plan({&face},false));
    for (auto& child : children) {
        child.parent = &face;
        if (!(std::cin >> child.hidden)) return 2;
        assert(visiblePath(child.parent,&face,true) && !visiblePath(&child,&root));
        assert(head.plan({&child},false));
    }
    assert(models.plan({&helmet},true) && models.plan({&copy},false));
    assert(models.apply() && head.apply() && helmet.hidden && !copy.hidden);
    for (auto& child : children) assert(visiblePath(&child,&root));
    head.restore(); models.restore();
    assert(face.hidden==hidden && !helmet.hidden && copy.hidden);
    for (auto& child : children) assert(!visiblePath(&child,&root));
    return 0;
}

int main(int argc, char** argv) {
    if (argc==2 && std::string(argv[1])=="--geometry") return geometry();
    if (argc==2 && std::string(argv[1])=="--replay") return replay();
    models();
    static_assert(candidate(0x3003) && isolated(0x3003) && isolated(1));
    static_assert(!candidate(0x1000) && !isolated(0x3007) && !isolated(0));
    static_assert(!helmetSlot(0,0x8D,true) && !helmetSlot(2,0x8D,false));
    static_assert(helmetSlot(0,0x3003,false) && helmetSlot(1,0x3003,false));
    static_assert(helmetSlot(12,0x3003,false) && !helmetSlot(32,0x3003,false));
    static_assert(helmetSlot(0,0x3007,false) && !isolated(0x3007));
    static_assert(allowMissingPart(false,false,false));
    static_assert(!allowMissingPart(false,true,false));
    static_assert(!allowMissingPart(true,false,false) && !allowMissingPart(true,true,false));
    static_assert(allowMissingPart(false,true,true));
    {
        Object avatar, neck{&avatar}, face{&neck,true}, group{&face}, hairPart{&group};
        Visibility<Ref> head;
        assert(visiblePath(face.parent,&avatar) && !visiblePath(&face,&avatar));
        assert(visiblePath(&group,&face,true) && !visiblePath(&group,&face));
        neck.hidden = true;
        assert(!visiblePath(face.parent,&avatar));
        neck.hidden = false;
        group.hidden = true;
        assert(!visiblePath(hairPart.parent,&face,true));
        group.hidden = false;
        assert(!visiblePath(&neck,&face,true));
        for (int i=0; i<100; ++i) {
            assert(head.plan({&face},false) && head.plan({&hairPart},false));
            assert(head.apply() && visiblePath(&hairPart,&avatar));
            head.restore();
            assert(face.hidden && hairPart.writes==0);
        }
        assert(head.plan({&face},false) && head.apply());
        head.restore(false);
        assert(!face.hidden && visiblePath(&hairPart,&avatar));
        assert(head.plan({&face},false) && head.apply());
        head.restore();
        assert(!face.hidden);
    }
    for (bool parked : {false,true}) {
        Object root, helmet{&root}, hair{&root,true}, prop{&root,true};
        Visibility<Ref> head, worn, copy;
        assert(head.plan({&hair},false) && worn.plan({&helmet},true) && copy.plan({&prop},false));
        assert(display(head,worn,copy,true,false));
        assert(!hair.hidden && helmet.hidden && !prop.hidden);
        if (parked) {
            assert(display(head,worn,copy,true,true));
            assert(!hair.hidden && helmet.hidden && prop.hidden);
        }
        // Scene::clear при діставанні зброї, зокрема з першої особи.
        head.restore(); copy.restore(); worn.restore();
        assert(hair.hidden && !helmet.hidden && prop.hidden);
    }
    Object root, other, helmet{&root}, hair{&root,true}, eyes{&root}, prop{&root,true};
    Visibility<Ref> v;
    auto stage = [&] {
        assert(v.plan(Ref{&hair},false));
        assert(v.plan(Ref{&eyes},false));
        assert(v.plan(Ref{&helmet},true));
        assert(v.plan(Ref{&helmet},true)); // той самий вузол у двох слотах
        assert(v.plan(Ref{&prop},false));
    };
    auto clean = [&] {
        assert(!helmet.hidden && hair.hidden && prop.hidden && !eyes.hidden && !eyes.writes);
    };
    assert(!v.plan({}, false) && !v.plan(Ref{&root},false));
    stage(); clean();
    assert(!v.plan(Ref{&helmet},false));
    v.restore(); clean();
    for (int i = 0; i < 100; ++i) {
        stage(); assert(v.apply() && v.ready());
        assert(helmet.hidden && !hair.hidden && !prop.hidden);
        v.restore(); v.restore(); clean();
    }
    assert(helmet.writes == 200);
    stage();
    assert(v.showCopy(false) && v.showCopy(true) && v.showCopy(true));
    assert(helmet.hidden && !hair.hidden && !prop.hidden);
    assert(v.showCopy(false) && v.ready());
    clean(); v.restore(); clean();
    stage(); prop.refuses = true;
    assert(!v.apply()); clean();
    prop.refuses = false;
    stage(); hair.parent = &other;
    assert(!v.apply()); v.restore(); clean();
    hair.parent = &root;
    stage(); helmet.hidden = true;
    assert(!v.apply()); v.restore(); assert(helmet.hidden);
    helmet.hidden = false;
    stage(); assert(v.apply());
    int old = helmet.writes;
    helmet.hidden = false; // зміну зробив інший власник
    assert(!v.ready());
    v.restore(); assert(helmet.writes == old); clean();
    stage(); assert(v.apply());
    hair.parent = &other;
    assert(!v.ready());
    v.restore(); assert(!hair.hidden && prop.hidden && !helmet.hidden);
    std::puts("PASS: FaceGen x100, removal, visibility x100, ARMO selection, rigid bounds, slot filters, rollback, external changes and reparenting");
}
