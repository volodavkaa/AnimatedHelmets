#include <RE/Skyrim.h>
#include <RE/B/BSModelDB.h>
#include <RE/B/BSFaceGenNiNode.h>
#include <RE/P/PlayerCamera.h>
#include <RE/M/MenuOpenCloseEvent.h>
#include <RE/T/TESCombatEvent.h>
#include <RE/T/TESActorLocationChangeEvent.h>
#include <RE/B/BGSActorCellEvent.h>
#include <SKSE/SKSE.h>
#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <fstream>
#include "Probe.h"
#include "Elbow.h"
#include "SpinePass.h"
#include "Places.h"
#include "Versions.h"

namespace helmets::probe {
constexpr auto next = RE::BSEventNotifyControl::kContinue;
using Object = RE::NiAVObject;
using Ref = RE::NiPointer<Object>;
using Node = RE::NiPointer<RE::NiNode>;
using Player = RE::PlayerCharacter;
using Part = RE::BGSHeadPart;
using Type = Part::HeadPartType;
using Armor = RE::TESObjectARMO;
using Tri = RE::BSTriShape;
std::ofstream logFile;
bool verbose{};

void log(const std::string& message) {
    if (logFile) logFile << message << std::endl;
}

bool readIni() {
    bool entry=true;
    std::ifstream ini("Data/SKSE/Plugins/AnimatedHelmets.ini");
    for (std::string line; std::getline(ini,line);) {
        std::erase_if(line,[](char c) { return c==' ' || c=='\t' || c=='\r'; });
        if (line=="DebugLogging=1") verbose=true;
        if (line=="AutoRemoveOnEntry=0") entry=false;
    }
    return entry;
}

// Змінні ESP читаємо за локальними ID. Їхні значення Skyrim зберігає в сейві.
struct MenuSettings {
    enum Index : unsigned { town, indoor, wilderness, combat, draw, hotkey, entryDefault, count };
    std::array<RE::TESGlobal*,count> globals{};
    bool defaultEntry{true};

    void bind() {
        defaultEntry=readIni();
        auto* data=RE::TESDataHandler::GetSingleton();
        if (!data) return;
        for (unsigned i=0;i<count;++i) {
            globals[i]=data->LookupForm<RE::TESGlobal>(0x800+i,"AnimatedHelmets.esp");
            if (!globals[i]) {
                globals={};
                return log("MCM globals missing, using defaults");
            }
        }
        log("MCM AnimatedHelmets.esp ready");
    }
    float value(Index i) const { return globals[i] ? globals[i]->value : -1.f; }
    unsigned key() const { return Options::key(value(hotkey)); }
    Options read() const {
        return {Options::flag(value(town),defaultEntry),Options::flag(value(indoor),defaultEntry),
                Options::flag(value(wilderness)),Options::flag(value(combat)),Options::flag(value(draw))};
    }
    void loaded() {
        if (globals[entryDefault]) globals[entryDefault]->value=defaultEntry ? 1.f : 0.f;
        const auto o=read();
        log(std::format("SETTINGS town={} indoor={} wilderness={} combat={} draw={} key={}",
            o.town,o.indoor,o.wilderness,o.combat,o.draw,key()));
    }
};

Place currentPlace(Player& player) {
    auto* cell=player.GetParentCell();
    if (!cell) return {};
    const bool interior=cell->IsInteriorCell();
    auto* location=interior ? cell->GetLocation() : player.GetCurrentLocation();
    if (!location) location=interior ? player.GetCurrentLocation() : cell->GetLocation();
    return classify(location,interior,[](const RE::BGSLocation& loc) {
        PlaceTags tags;
        for (auto* keyword:loc.GetKeywords())
            if (keyword && !keyword->formEditorID.empty()) tags.add(keyword->formEditorID.c_str());
        return tags;
    },cell->GetFormID());
}

bool below(Object* node, Object* root, bool visible = false) {
    for (int depth = 0; node && depth < 96; ++depth, node = node->parent) {
        if (visible && node->GetAppCulled()) return false;
        if (node == root) return true;
    }
    return false;
}

// З вдягненої моделі беремо лише підказку щодо масштабу. Нульовий
// радіус не заважає використанню моделі предмета з ARMO.
bool visibleHelmet(Object* object, float& radius, unsigned depth = 0) {
    if (!object || object->GetAppCulled() || depth > 12) return false;
    if (auto* node = object->AsNode()) {
        bool visible = false;
        for (auto& child : node->GetChildren())
            if (visibleHelmet(child.get(), radius, depth+1)) visible = true;
        return visible;
    }
    auto* shape = object->AsGeometry();
    if (!shape) return false;
    const auto r = shape->GetModelData().modelBound.radius;
    if (std::isfinite(r)) radius = std::max(radius,r);
    return true;
}

struct Piece {
    Tri* mesh;
    RE::NiTransform local;
};

struct GroundModel {
    std::vector<Piece> pieces;
    GroundBounds bounds;

    // Зберігаємо просторове розташування деталей, не переносимо
    // фізику предмета із землі на скелет персонажа.
    bool collect(Object* object, const RE::NiTransform& parent, unsigned depth = 0) {
        if (!object || object->GetAppCulled()) return true;
        if (depth > 12 || object->controllers) return false;
        const auto transform = parent * object->local;
        if (!std::isfinite(transform.scale) || transform.scale <= 0) return false;
        for (const auto& row : transform.rotate.entry)
            for (float x : row) if (!std::isfinite(x) || std::abs(x)>1.01f) return false;
        if (auto* node = object->AsNode()) {
            for (auto& child : node->GetChildren())
                if (!collect(child.get(),transform,depth+1)) return false;
            return true;
        }
        auto* mesh = object->AsTriShape();
        if (!mesh) return false;
        const auto& sphere = mesh->GetModelData().modelBound;
        const auto center = transform * sphere.center;
        const auto& data = mesh->GetTrishapeRuntimeData();
        if (!bounds.add({center.x, center.y, center.z}, sphere.radius * transform.scale,
                data.vertexCount, data.triangleCount, !!mesh->GetGeometryRuntimeData().skinInstance,
                !!mesh->controllers, !!mesh->collisionObject)) return false;
        pieces.push_back({mesh, transform});
        return true;
    }

    Ref clone(const RE::NiTransform& pose) const {
        Node group;
        if (pieces.size()>1) {
            group.reset(RE::NiNode::Create(static_cast<std::uint16_t>(pieces.size())));
            if (!group) return {};
            group->local = pose;
        }
        for (const auto& piece : pieces) {
            Ref part{piece.mesh->Clone()};
            if (!part || part.get() == piece.mesh || part->parent || !part->AsTriShape()) return {};
            if (!group) {
                part->local = pose * piece.local;
                return part;
            }
            part->local = piece.local;
            group->AttachChild(part.get());
            if (part->parent != group.get()) return {};
        }
        return Ref{group.get()};
    }
};

struct Helmet {
    Armor* item{};
    RE::TESObjectARMA* addon{};
    Object* node{};
};

bool findHelmet(RE::BipedAnim& biped, Armor* skin, Helmet& result) {
    for (unsigned i = 0; i < RE::BIPED_OBJECTS::kEditorTotal; ++i) {
        auto& slot = biped.objects[i];
        auto* item = slot.item ? slot.item->As<Armor>() : nullptr;
        if (!item) continue;
        const auto mask = static_cast<std::uint32_t>(item->GetSlotMask());
        if (!helmetSlot(i, mask, item == skin)) continue;
        if (verbose) log(std::format("slot={} ARMO={:08X} mask={:08X} ARMA={:08X} clone={} hidden={}",
            i + 30, item->GetFormID(), mask, slot.addon ? slot.addon->GetFormID() : 0,
            !!slot.partClone, slot.partClone && slot.partClone->GetAppCulled()));
        if (!isolated(mask)) return false;
        if (result.item && item != result.item) return false;
        result.item = item;
        if (!slot.partClone) continue;
        if (!slot.addon || !isolated(static_cast<std::uint32_t>(slot.addon->GetSlotMask()))) return false;
        if (result.node && (result.node != slot.partClone.get() || result.addon != slot.addon)) return false;
        result.node = slot.partClone.get();
        result.addon = slot.addon;
    }
    return result.item && result.node && result.addon;
}

// Калібрування Ground у кадрі 98. Для руху знімаємо цю опору й
// переносимо модель у простір поточної пози з відповідного кліпу.
RE::NiTransform placement(bool female, const RE::NiPoint3& center, float scale) {
    RE::NiTransform t;
    const float axes[3][3] = {{.3955f, .9183f, -.0175f},
                              {-.1228f, .0717f, .9898f},
                              {.9102f, -.3893f, .1411f}};
    std::memcpy(t.rotate.entry, axes, sizeof(axes));
    t.scale = scale;
    auto pos = female ? RE::NiPoint3{-19.1445f,18.2287f,10.2801f} : RE::NiPoint3{-19.4086f,19.1552f,11.4787f};
    t.translate = pos - (t.rotate * center) * t.scale;
    return t;
}

Ref prepare(const Helmet& h, bool female) {
    const auto slot = worldSlot(female, !h.item->worldModels[0].model.empty(),
        !h.item->worldModels[1].model.empty());
    if (!slot) {
        log("ARMO has no world model");
        return {};
    }
    auto& ground = h.item->worldModels[*slot];
    if (verbose) log(std::format("model={} ARMO={:08X} slot={} swaps={}", ground.model.c_str(),
        h.item->GetFormID(), *slot, ground.numAlternateTextures));
    if (!modelPath(ground.model.c_str()) || ground.numAlternateTextures) {
        log("invalid ARMO path or unsupported world texture replacement");
        return {};
    }
    float hint = 0;
    if (!visibleHelmet(h.node, hint)) {
        log("worn helmet already hidden");
        return {};
    }
    Node loaded;
    const auto status = RE::BSModelDB::Demand(ground.GetModel(), loaded, {});
    if (status != RE::BSResource::ErrorCode::kNone || !loaded) {
        log(std::format("world mesh load error={}", static_cast<int>(status)));
        return {};
    }
    GroundModel model;
    if (!model.collect(loaded.get(), RE::NiTransform{})) {
        log("ARMO contains invalid, skinned or animated geometry");
        return {};
    }
    const auto scale = model.bounds.fitScale(hint);
    if (!scale) {
        log("ARMO has no visible geometry or invalid item dimensions");
        return {};
    }
    const auto c = model.bounds.center();
    if (verbose) log(std::format("ARMO ground parts={} radius={:.3f} wornHint={:.3f} scale={:.3f}",
        model.pieces.size(), model.bounds.radius(), hint, *scale));
    Ref copy = model.clone(placement(female, {c[0],c[1],c[2]}, *scale));
    if (!copy) {
        log("rigid clone unavailable or already attached");
        return {};
    }
    copy->name = "AnimatedHelmets_Underarm";
    copy->SetAppCulled(true);
    return copy;
}

RE::NiTransform transform(elbow::Pose p) {
    RE::NiTransform result;
    elbow::write(result.rotate.entry,p.rotation);
    result.translate = {p.x,p.y,p.z};
    return result;
}

using Joint = elbow::DrivenJoint<Ref,RE::NiMatrix3>;

struct Armature;
using Spine = SpinePass<RE::NiNode,RE::NiUpdateData,Armature>;
using DownwardMethod = void (RE::NiNode::*)(RE::NiUpdateData&,std::uint32_t);
static_assert(std::is_same_v<decltype(&RE::NiNode::UpdateDownwardPass),DownwardMethod>);
static_assert(std::is_same_v<decltype(&RE::NiNode::UpdateSelectedDownwardPass),DownwardMethod>);
static_assert(std::is_same_v<decltype(&RE::NiNode::UpdateRigidDownwardPass),DownwardMethod>);
static_assert(std::is_same_v<decltype(&RE::NiNode::UpdateTransformAndBounds),
    void (RE::NiNode::*)(RE::NiUpdateData&)>);

struct Armature {
    const elbow::Clip* clip{};
    std::array<Joint,elbow::count> joints{};
    RE::NiTransform item;
    unsigned samples{}, refreshed{};
    Object* root{};  // Scene тримає посилання до від'єднання Spine.
    elbow::Coverage coverage;
    bool relaxed{};

    // Викликається в самому проході скелета, перед розрахунком world.
    // Жодних задач SKSE, повторних Update, пошуку гравця чи перемикань моделі.
    void beforeWorld(RE::NiNode& anchor) {
        if (relaxed || !samples || joints[0].node.get()!=&anchor || !below(&anchor,root) || !valid()) return;
        coverage.check(joints,samples);
    }

    void report(const char* stage) const {
        elbow::Coverage c;
        {
            auto lock=Spine::lockPose();
            c=coverage;
        }
        log(std::format("{} frames={} forearmRefreshed={} spine={} covered={} corrected={} carryFixes={}",
            stage,samples,refreshed,c.passes,c.covered,c.corrected,c.carryFixes));
    }

    bool bind(RE::NiNode& anchor, Object& copy, bool female) {
        clip = female ? &elbow::female : &elbow::male;
        item = transform(clip->inverseHold) * copy.local;
        unsigned found = 0;
        for (unsigned i=0; i<elbow::count; ++i) {
            const auto& bone = elbow::bones[i];
            auto* node = i ? anchor.GetObjectByName(bone.name) : &anchor;
            if (!node || !node->parent || !node->AsNode() || !below(node,&anchor)) {
                if (!bone.required) continue;
                log(std::format("missing joint {}", bone.name));
                return false;
            }
            joints[i].node.reset(node);
            joints[i].parent.reset(node->parent);
            ++found;
        }
        if (verbose) log(std::format("Elbow {} joints={}/{}", female ? "Female" : "Male", found, elbow::count));
        return true;
    }

    bool valid() const {
        for (const auto& joint : joints)
            if (joint.node && (joint.node->parent != joint.parent.get() ||
                !below(joint.node.get(),joints[0].node.get()))) return false;
        return clip != nullptr;
    }

    // Обчислюємо позу в просторі грудної клітки з поточних local.
    // world ще може містити попередній кадр. Масштаб кисті не повинен
    // змінювати розмір шолома при переході між опорами.
    elbow::Pose support(unsigned joint, elbow::Pose offset) const {
        RE::NiTransform local;
        for (auto* n=joints[joint].node.get(); n != joints[0].node.get(); n=n->parent)
            local=n->local*local;
        local.scale=1;
        const auto p=local*transform(offset);
        return {elbow::read(p.rotate.entry),p.translate.x,p.translate.y,p.translate.z};
    }

    bool pose(Object& copy, const View& v) {
        auto lock=Spine::lockPose();
        relaxed=false;
        const elbow::Cursor cursor(*clip,v.frame,v.fromHold);
        const auto& arm = joints[elbow::forearm];
        if (arm.owned && arm.node->local.rotate != arm.last) ++refreshed;
        ++samples;
        for (unsigned i=0; i<elbow::count; ++i)
            if (joints[i].node) joints[i].apply(cursor.joint(i),elbow::weight(v.frame,elbow::bones[i].left));
        if (v.rigid == Model::unavailable && v.frame != 177) return true;
        const auto hand = support(elbow::hand,cursor.offset(&elbow::Frame::hand));
        const auto forearm = support(elbow::forearm,cursor.offset(&elbow::Frame::forearm));
        const auto head = support(elbow::head,cursor.offset(&elbow::Frame::head));
        if (v.frame == 29 || v.frame == 177) {
            const auto gap=(transform(head).translate-transform(hand).translate).Length();
            if (verbose) log(std::format("CONTACT frame={:.0f} headHandGap={:.3f}", v.frame, gap));
            if (!std::isfinite(gap) || gap > 8) return false;
        }
        const auto armPose = elbow::blend(hand,forearm,static_cast<float>(v.armWeight));
        const auto target = elbow::blend(armPose,head,elbow::headWeight(v.frame));
        if (!std::isfinite(elbow::dot(target.rotation,target.rotation)) ||
            !(transform(target).translate.Length() < 120)) return false;
        copy.local = transform(target)*item;
        return true;
    }
};

struct Scene {
    Ref root, face, original, copy;
    Node anchor;
    Visibility<Ref> head, changes, prop;
    RE::FormID armor{};
    std::uint64_t revision{};
    Armature rig;
    bool rigid{}, parked{};

    void refresh() {
        RE::NiUpdateData update{};
        update.flags.set(RE::NiUpdateData::Flag::kDirty);
        Spine::ManualUpdate own(update);
        anchor->Update(update);
    }

    // Не замінюємо HeadPart у TESNPC. Працюємо лише з наявними вузлами
    // FaceGen, імена яких підтверджено чинними записами персонажа.
    bool faceParts(RE::TESNPC& npc) {
        bool ready = true;
        auto inspect = [&](Part* part, bool essential, bool extra) {
            auto* node = !part->formEditorID.empty() ? face->GetObjectByName(part->formEditorID) : nullptr;
            const bool accepted = node ? node != face.get() && node->AsGeometry() &&
                visiblePath<Object>(node->parent, face.get(), true) && head.plan(Ref{node}, false) :
                allowMissingPart(essential, !part->model.empty(), extra);
            if (verbose) log(std::format("HDPT={:08X} name={} node={} model={} extra={} accepted={}",
                part->GetFormID(), part->formEditorID.c_str(), !!node, !part->model.empty(), extra, accepted));
            return accepted;
        };
        for (auto type : {Type::kFace, Type::kEyes, Type::kHair, Type::kFacialHair, Type::kEyebrows}) {
            auto* part = npc.GetCurrentHeadPartByType(type);
            const bool essential = type == Type::kFace || type == Type::kEyes || type == Type::kHair;
            if (!part) {
                if (verbose) log(std::format("HDPT type={} absent", static_cast<unsigned>(type)));
                if (essential) ready = false;
                continue;
            }
            if (!inspect(part, essential, false)) ready = false;
            for (auto* extra : part->extraParts)
                if (extra && !extra->model.empty() && !inspect(extra, false, true)) ready = false;
        }
        return ready;
    }

    bool stage(Player& p, const std::atomic_uint64_t& equipment, RE::FormID expected=0, bool automatic=false) {
        const auto reject=[automatic](const char* reason) {
            log(std::format("SKIP {}",reason));
            if (!automatic) RE::DebugNotification("Animated Helmets: skipped. See AnimatedHelmets.log");
            return false;
        };
        revision = equipment.load();
        const auto& biped = p.GetBiped(false);
        auto* npc = p.GetActorBase();
        root.reset(p.Get3D(false));
        face.reset(p.GetFaceNodeSkinned());
        if (verbose) log(automatic ? "AUTO inspect third person" : "H inspect third person");
        if (verbose) log(std::format("root={} biped={} face={} hidden={} linked={}", !!root, !!biped, !!face,
            face && face->GetAppCulled(), face && below(face.get(), root.get())));
        if (!root || !npc || !biped || !face || face == root || !face->AsNode())
            return reject("face root unavailable");
        if (!visiblePath<Object>(face->parent, root.get()))
            return reject("face ancestor unavailable or hidden");
        Helmet h;
        if (!findHelmet(*biped, p.GetSkin(), h) || p.GetWornArmor(h.item->GetFormID()) != h.item)
            return reject("missing, combined or ambiguous helmet");
        if (expected && h.item->GetFormID()!=expected) return false;
        if (face->GetAppCulled() && !(static_cast<std::uint32_t>(h.item->GetSlotMask()) & 1u))
            return reject("hidden face without head slot");
        if (!head.plan(face, false)) return reject("face root detached");
        const bool ready = faceParts(*npc);
        if (!ready && verbose) {
            for (auto& child : face->AsNode()->GetChildren())
                if (child) log(std::format("FaceGen child={} geo={} hidden={}", child->name.c_str(),
                    !!child->AsGeometry(), child->GetAppCulled()));
        }
        if (!ready) return reject("incomplete FaceGen parts");
        auto* spine = root->GetObjectByName("NPC Spine2 [Spn2]");
        if (!spine || !spine->AsNode() || !below(spine, root.get(), true) ||
            !below(h.node, root.get(), true) || below(spine, h.node) ||
            below(face.get(), h.node) || below(h.node, face.get()))
            return reject("anchor unavailable or helmet already hidden");
        original.reset(h.node);
        anchor.reset(spine->AsNode());
        armor = h.item->GetFormID();
        copy = prepare(h, npc->IsFemale());
        if (!copy) return reject("no usable ARMO world model");
        if (!rig.bind(*anchor,*copy,npc->IsFemale())) return reject("incomplete armature");
        if (equipment.load() != revision || root.get() != p.Get3D(false) ||
            face.get() != p.GetFaceNodeSkinned() || !below(original.get(), root.get(), true) ||
            !changes.plan(original, true)) return reject("scene changed during preparation");
        anchor->AttachChild(copy.get());
        if (copy->parent != anchor.get()) return reject("attach failed");
        RE::NiUpdateData update{};
        copy->Update(update);
        if (!prop.plan(copy, false) || !valid(p,equipment.load()))
            return reject("scene changed before playback");
        rig.root=root.get();
        const REL::Relocation<std::uintptr_t> table{RE::VTABLE_NiNode[0]};
        const auto region=REL::Module::get().segment(REL::Segment::rdata);
        const bool bound=Spine::prepare(*anchor,table.address(),region.address(),region.size()) &&
            Spine::attach(*anchor,rig,equipment,revision);
        if (!bound || verbose) log(bound ? "SPINE player Spn2 bound" : "SPINE unsupported node, task only");
        return true;
    }

    bool present(const View& v) {
        if (!rig.pose(*copy,v)) return false;
        const bool useCopy = v.rigid == Model::world;
        if (useCopy != rigid || parked) {
            if (!display(head,changes,prop,useCopy,false)) return false;
            if (verbose && parked) log("RESUME arm");
            parked=false;
            rigid=useCopy;
            if (verbose) log(std::format("VIEW frame={:.2f} copy={} faceVisible={}",
                v.frame,rigid,!face->GetAppCulled()));
        }
        refresh();
        return true;
    }

    bool park(bool live) {
        if (parked) return true;
        if (!rigid || !display(head,changes,prop,true,true)) return false;
        {
            auto lock=Spine::lockPose();
            rig.relaxed=true;
            for (auto& joint : rig.joints) joint.restore();
        }
        parked=true;
        if (live) refresh();
        return true;
    }

    bool sameNodes(Player& p) const {
        return p.Get3D(false)==root.get() && p.GetFaceNodeSkinned()==face.get() && attached(p);
    }

    bool valid(Player& p, std::uint64_t current) const {
        return revision==current && sameNodes(p) && below(face.get(),root.get()) &&
            below(anchor.get(),root.get()) && below(original.get(),root.get()) &&
            head.ready() && changes.ready() && prop.ready() && rig.valid();
    }

    bool attached(Player& p) const {
        const auto& biped = p.GetBiped(false);
        if (!biped) return false;
        for (const auto& slot : biped->objects)
            if (slot.partClone.get() == original.get() && slot.item && slot.item->GetFormID() == armor)
                return true;
        return false;
    }

    void clear(Player* player = nullptr) {
        Spine::detach(rig);
        // Після звичайного зняття спорядження FaceGen може залишитися тим
        // самим. Не можна знову приховати вже відкриту голову старим прапорцем.
        const bool owner = !player || (root.get() == player->Get3D(false) &&
            face.get() == player->GetFaceNodeSkinned() && attached(*player) &&
            player->GetWornArmor(armor) != nullptr);
        head.restore(owner);
        prop.restore();
        changes.restore();
        if (anchor && copy && copy->parent == anchor.get()) anchor->DetachChild(copy.get());
        for (auto& joint : rig.joints) joint.restore();
        if (anchor && rig.samples && player && player->Get3D(false)==root.get() && below(anchor.get(),root.get())) {
            refresh();
        }
        rig = {};
        rigid = parked = false;
        copy.reset(); original.reset(); anchor.reset(); face.reset(); root.reset();
    }
};

using Input = RE::InputEvent*;
class Probe final : public RE::BSTEventSink<Input>, public RE::BSTEventSink<RE::TESEquipEvent>,
                    public RE::BSTEventSink<RE::TESCombatEvent>,
                    public RE::BSTEventSink<RE::TESActorLocationChangeEvent>,
                    public RE::BSTEventSink<RE::BGSActorCellEvent>,
                    public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    using Clock = std::chrono::steady_clock;
    Scene scene;
    Controller controller;
    elbow::Playback playback;
    Clock::time_point last{};
    Binding binding{};
    CombatWatch combatWatch;
    Visits visits;
    MenuSettings settings;
    std::uint64_t generation{};
    std::atomic_uint64_t equipment{}, session{};
    std::atomic_bool enabled{}, active{}, busy{}, pollPending{}, keyPending{};
    std::optional<std::uint64_t> down;
    std::atomic<RE::FormID> tracked{};
    std::atomic_uint64_t menuSerial{};
    std::uint64_t downMenu{}, lastMenu{};
    Context previous{Context::free};
    bool paused{};

    static const char* reason(Context c) {
        switch (c) {
        case Context::free: return "free";
        case Context::menu: return "menu";
        case Context::dialogue: return "dialogue";
        case Context::airborne: return "airborne";
        case Context::camera: return "camera";
        case Context::hands: return "hands";
        case Context::mount: return "mount";
        case Context::swimming: return "swimming";
        case Context::furniture: return "furniture";
        case Context::controls: return "controls";
        case Context::forced: return "forced";
        case Context::dead: return "death";
        default: return "unloaded";
        }
    }

    static Activity activity(Player* p) {
        auto* camera = RE::PlayerCamera::GetSingleton();
        auto* ui = RE::UI::GetSingleton();
        auto* map = RE::ControlMap::GetSingleton();
        if (!p || !ui || !map || !camera || ui->IsMenuOpen(RE::MainMenu::MENU_NAME))
            return {Context::unloaded};
        if (ui->GameIsPaused() || ui->IsItemMenuOpen() || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) ||
            ui->IsMenuOpen(RE::Console::MENU_NAME)) return {Context::menu};
        auto* state=p->AsActorState();
        if (!state || !p->Get3D(false)) return {Context::unloaded};
        if (p->IsDead()) return {Context::dead};
        const bool combat=p->IsInCombat();
        // Під час зміни камери копію вже може бути приховано.
        // Перевіряємо руки першими, щоб шолом не повернувся під руку після бою.
        if (p->IsAttacking() || p->IsBlocking() || state->GetWeaponState()!=RE::WEAPON_STATE::kSheathed)
            return {Context::hands,combat};
        if (!camera->IsInThirdPerson()) return {Context::camera,combat};
        if (p->IsInKillMove() || p->IsInRagdollState()) return {Context::forced,combat};
        if (p->IsOnMount()) return {Context::mount,combat};
        if (state->IsSwimming() || state->IsFlying()) return {Context::swimming,combat};
        if (state->GetSitSleepState()!=RE::SIT_SLEEP_STATE::kNormal) return {Context::furniture,combat};
        if (ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) return {Context::dialogue,combat};
        if (p->IsInMidair()) return {Context::airborne,combat};
        if (!map->IsFightingControlsEnabled() || map->GetRuntimeData().textEntryCount)
            return {Context::controls,combat};
        return {Context::free,combat};
    }

    void stop(const char* why) {
        if (active) log(std::format("RESTORE {} frame={:.2f}",why,playback.frame));
        controller.reset(*this);
        if (scene.root || active) release();
    }
    // Зміна одягу може перебудувати 3D без заміни самого шолома.
    // Повторно знаходимо вузли тільки для чинного предмета в цьому сеансі.
    bool ensureScene(Player& player) {
        const auto id=tracked.load();
        const auto serial=equipment.load();
        if (!id || serial!=scene.revision) return false;
        if (scene.valid(player,serial)) return true;
        if (scene.sameNodes(player)) return false;
        if (!player.GetWornArmor(id)) return false;
        scene.clear(&player);
        if (!scene.stage(player,equipment,id) || serial!=equipment.load()) return false;
        log("REBIND same helmet");
        return scene.present(controller.currentView());
    }

    Motion checkVisit(Player* player, const Activity& ctx, bool manual, Options options) {
        if (!visits.pending() || !visits.take(ctx.context==Context::menu)) return Motion::none;
        if (!player || ctx.context==Context::unloaded || ctx.context==Context::dead) {
            visits.reset();
            return Motion::none;
        }
        if (!player->GetParentCell()) return Motion::none;
        const auto place=currentPlace(*player);
        const bool carrying=active && controller.settled()==Pose::arm;
        const bool allow=(!active || carrying) && controller.motion()==Motion::none &&
            !manual && !keyPending && ctx.canTap() &&
            !player->AsActorState()->IsSneaking() && !player->IsTrespassing();
        const bool changed=visits.different(place);
        const auto request=visits.arrive(place,allow,carrying,options);
        if (request==Motion::none) {
            if (place.location && changed)
                log(std::format("VISIT skip location={:08X} interior={} context={} combat={} active={}",
                    place.location,place.interior,reason(ctx.context),ctx.combat,active.load()));
            return Motion::none;
        }
        if (request==Motion::remove)
            log(std::format("AUTO remove location={:08X} interior={}",place.location,place.interior));
        return request;
    }

    void update(bool toggle, std::uint64_t revision) {
        auto* player=Player::GetSingleton();
        const auto options=settings.read();
        Activity ctx=activity(player);
        if (!options.combat && combatWatch.pending()) combatWatch.dismiss();
        const bool event=options.combat && combatWatch.pending();
        const bool inCombat=ctx.combat;
        ctx.combat=inCombat || event;
        const auto action=ctx.decide(controller.motion(),scene.parked,options);
        const auto visit=checkVisit(player,ctx,toggle,options);
        const bool automatic=visit==Motion::remove;
        if (action==Action::reset) return stop(reason(ctx.context));
        toggle=toggle && ctx.canTap() && revision==equipment.load();
        const auto menu=menuSerial.load();
        if (active) {
            if (equipment.load()!=scene.revision) return stop("helmet changed");
            if (previous!=ctx.context) {
                previous=ctx.context;
                if (verbose) log(std::format("CONTEXT {} frame={:.2f}",reason(previous),playback.frame));
            }
            if (action==Action::pause) {
                paused=true;
                return;
            }
            if (action==Action::finish) {
                visits.veto();
                log(std::format("AUTO immediate reason={} weaponState={} combat={} event={}",
                    reason(ctx.context),static_cast<unsigned>(player->AsActorState()->GetWeaponState()),inCombat,event));
                return stop(ctx.context==Context::hands ? "hands" : "combat");
            }
            if (action==Action::park && scene.parked) return;
            if (action==Action::park) {
                const bool live=ctx.context!=Context::camera && scene.valid(*player,equipment.load());
                if (!controller.park(binding) || !scene.park(live)) return stop(reason(ctx.context));
                busy=true;
                paused=true;
                if (verbose) log(std::format("PARK {}",reason(ctx.context)));
                return;
            }
            if (scene.parked) toggle=false;
            if (!ensureScene(*player)) return stop("scene");
            if (scene.parked && visit==Motion::putOn && !scene.present(controller.currentView()))
                return stop("resume");
        } else {
            if ((!toggle && !automatic) || revision!=equipment.load()) return;
            if (!scene.stage(*player,equipment,0,automatic) || revision!=equipment.load() ||
                (automatic && (!activity(player).canTap() || visits.pending()))) {
                scene.clear(player);
                return;
            }
            binding={revision+1,++generation};
            combatWatch.begin(generation);
            tracked=scene.armor;
            last=Clock::now();
            lastMenu=menu;
            active=true;
        }
        const auto now=Clock::now();
        // Меню може призупинити й саму доставку подій вводу.
        const auto elapsed=std::chrono::duration<double>(now-last).count();
        const double dt=paused || (menu!=lastMenu && elapsed>.066) ? 0. : elapsed;
        paused=false;
        lastMenu=menu;
        last=now;
        Tick tick{};
        tick.id=binding;
        tick.fit={true,true,true,true,false};
        tick.allowed=tick.thirdPerson=tick.carryActive=true;
        tick.elapsedMs=static_cast<std::uint32_t>(std::min(1000.,dt*1000));
        if (controller.motion()!=Motion::none) {
            tick.sample=playback.advance(*scene.rig.clip,dt);
        } else if (visit==Motion::putOn) {
            log("AUTO putOn wilderness");
            tick.autoWear=true;
        } else if (action==Action::putOn) {
            log(std::format("AUTO putOn combat={} event={}",inCombat,event));
            tick.autoWear=true;
        } else if (automatic) {
            tick.autoRemove=true;
        } else if (toggle && revision == equipment.load()) {
            // Тривалість і незмінність спорядження вже перевірені в обробнику H.
            tick.key=Key::down;
            controller.tick(tick,*this);
            tick.elapsedMs=0;
            tick.key=Key::up;
        } else if (controller.settled()==Pose::arm) {
            tick.carryActive=scene.present({Model::world,1,98});
        } else {
            return stop("stale input");
        }
        const auto result=controller.tick(tick,*this);
        busy=controller.motion()!=Motion::none;
        if (result == Result::cancelled) log(std::format("CANCEL frame={:.2f}",playback.frame));
        if (result == Result::complete && controller.settled()==Pose::head) log("COMPLETE putOn");
    }

public:
    void watchPlaces(RE::ScriptEventSourceHolder& source) {
        settings.bind();
        source.AddEventSink<RE::TESActorLocationChangeEvent>(this);
        if (auto* player=Player::GetSingleton())
            player->AsBGSActorCellEventSource()->AddEventSink(this);
    }
    bool start(Binding id, Motion motion, std::uint64_t play) {
        if (binding!=id) return false;
        playback.begin(motion,play);
        last=Clock::now();
        busy=true;
        log(std::format("BEGIN {} ARMO={:08X}",motion==Motion::remove ? "remove" : "putOn",scene.armor));
        return true;
    }
    bool present(Binding id, const View& view) {
        return binding==id && scene.present(view);
    }
    bool hold(Binding id, const View&) {
        if (binding!=id || !scene.rigid || scene.face->GetAppCulled()) return false;
        if (verbose) scene.rig.report("HOLD");
        else log("HOLD");
        return true;
    }
    void release() {
        combatWatch.clear();
        active=busy=false;
        tracked=0;
        previous=Context::free;
        paused=false;
        if (verbose && scene.rig.samples) scene.rig.report("POSE");
        scene.clear(Player::GetSingleton());
        binding={};
    }
    void reset(bool running) {
        enabled = false;
        ++session;
        ++equipment;
        stop("load");
        visits.reset();
        if (running) {
            settings.loaded();
            visits.changed(false);
        }
        enabled = running;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActorLocationChangeEvent* e,
        RE::BSTEventSource<RE::TESActorLocationChangeEvent>*) override {
        if (e && enabled && e->actor && e->actor.get()==Player::GetSingleton())
            visits.changed(false);
        return next;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::BGSActorCellEvent* e,
        RE::BSTEventSource<RE::BGSActorCellEvent>*) override {
        if (e && enabled && e->flags==RE::BGSActorCellEvent::CellFlag::kEnter)
            visits.changed(false);
        return next;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* e,
        RE::BSTEventSource<RE::TESEquipEvent>*) override {
        if (e && e->actor.get()==Player::GetSingleton() && changesHelmet(tracked.load(),e->baseObject))
            ++equipment;
        return next;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESCombatEvent* e,
        RE::BSTEventSource<RE::TESCombatEvent>*) override {
        const auto token=combatWatch.ticket();
        if (!e || (!token && !visits.pending()) || !enabled) return next;
        // У події тільки фіксуємо вхід гравця в бій. Усі зміни 3D залишаються в update.
        if (auto* player=Player::GetSingleton()) {
            const bool entering=e->newState==RE::ACTOR_COMBAT_STATE::kCombat;
            const bool actor=e->actor.get()==player, target=e->targetActor.get()==player;
            if (entering && (actor || target)) visits.veto();
            combatWatch.notify(token,entering,actor,target);
        }
        return next;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (e) ++menuSerial;
        if (e && enabled && !e->opening && e->menuName==RE::LoadingMenu::MENU_NAME)
            visits.changed(false);
        return next;
    }
    RE::BSEventNotifyControl ProcessEvent(Input const* events, RE::BSTEventSource<Input>*) override {
        if (!enabled) { down.reset(); return next; }
        bool toggle = false;
        const auto revision = equipment.load();
        const auto menu=menuSerial.load();
        for (auto* e = events ? *events : nullptr; e; e = e->next) {
            auto* b = e->AsButtonEvent();
            if (!b || b->GetDevice() != RE::INPUT_DEVICE::kKeyboard || b->GetIDCode()!=settings.key()) continue;
            if (b->IsDown()) {
                visits.veto();
                down.reset();
                if (!busy && !keyPending && activity(Player::GetSingleton()).canTap()) {
                    down=revision;
                    downMenu=menu;
                }
            } else if (b->IsUp()) {
                toggle = !busy && down && *down==revision && menu==downMenu && b->HeldDuration()<.4f;
                down.reset();
            }
        }
        // Перевірка поточного стану в черзі не поглинає відпускання H.
        if (!toggle && !active && !visits.ready()) return next;
        auto& pending = toggle ? keyPending : pollPending;
        if (pending.exchange(true)) return next;
        const auto current = session.load();
        const bool wasActive = active.load();
        SKSE::GetTaskInterface()->AddTask([this, toggle, current, revision, wasActive, menu] {
            (toggle ? keyPending : pollPending) = false;
            if (!enabled || session.load() != current) return;
            if (toggle && wasActive != active.load()) return;
            try {
                update(toggle && menu==menuSerial.load(),revision);
            } catch (const std::exception& e) {
                stop("exception");
                log(e.what());
            }
        });
        return next;
    }
};

void message(SKSE::MessagingInterface::Message* msg) {
    static auto* probe = new Probe;
    using M = SKSE::MessagingInterface;
    if (msg->type == M::kDataLoaded) {
        if (auto path = SKSE::log::log_directory()) logFile.open(*path / "AnimatedHelmets.log");
        auto* input = RE::BSInputDeviceManager::GetSingleton();
        auto* source = RE::ScriptEventSourceHolder::GetSingleton();
        auto* ui=RE::UI::GetSingleton();
        if (!input || !source || !ui) return log("ERROR no event sources");
        ui->AddEventSink<RE::MenuOpenCloseEvent>(probe);
        source->AddEventSink<RE::TESEquipEvent>(probe);
        source->AddEventSink<RE::TESCombatEvent>(probe);
        input->AddEventSink(probe);
        log(std::format("AnimatedHelmets {} / Skyrim {} / {}",version.string("."),
            REL::Module::get().version().string("."), REL::Module::IsSE() ? "SE" : "AE"));
        probe->watchPlaces(*source);
    } else if (msg->type == M::kPreLoadGame) probe->reset(false);
    else if (msg->type == M::kPostLoadGame || msg->type == M::kNewGame) probe->reset(true);
}
} // namespace helmets::probe

extern "C" __declspec(dllexport) constinit auto SKSEPlugin_Version = [] {
    SKSE::PluginVersionData info;
    info.PluginVersion(helmets::version);
    info.PluginName("AnimatedHelmets");
    info.AuthorName("volodavkaa");
    info.CompatibleVersions(helmets::runtimes);
    return info;
}();

extern "C" __declspec(dllexport) bool SKSEPlugin_Query(const SKSE::QueryInterface* skse, SKSE::PluginInfo* info) {
    if (!skse || !info) return false;
    *info = {SKSE::PluginInfo::kVersion, "AnimatedHelmets", helmets::version.pack()};
    return !skse->IsEditor() && helmets::supports(skse->RuntimeVersion());
}

extern "C" __declspec(dllexport) bool SKSEPlugin_Load(const SKSE::LoadInterface* skse) {
    if (!skse || skse->IsEditor() || !helmets::supports(skse->RuntimeVersion()) ||
        REL::Module::get().version() != skse->RuntimeVersion() || REL::Module::FindAddressLibrary().empty())
        return false;
    SKSE::Init(skse);
    auto* messages = SKSE::GetMessagingInterface();
    return messages && SKSE::GetTaskInterface() && messages->RegisterListener(helmets::probe::message);
}
