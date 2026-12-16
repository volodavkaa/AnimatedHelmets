#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>

namespace helmets::probe {

// Спільний для SE/AE інтерфейс NiNode до UpdateUpwardPass включно.
// VR має іншу розкладку. Тимчасова таблиця лише одного Spn2 гравця.
// У таблиці рушія нічого не змінюємо. Зберігаємо й запис RTTI перед нею.
// Під час проходу рушія працюємо тільки з локальними поворотами.
template<class Node, class Data, class Rig>
class SpinePass {
    using Address = std::uintptr_t;
    using Down = void (*)(Node*, Data&, std::uint32_t);
    using Bounds = void (*)(Node*, Data&);
    static constexpr unsigned size = 0x3E;
    static inline std::array<Address,size+1> local{};
    static inline std::array<Address,size+1> snapshot{};
    static inline Address original{};
    static inline std::array<Down,3> down{};
    static inline Bounds bounds{};
    static inline Node* anchor{};
    static inline Rig* rig{};
    static inline const std::atomic_uint64_t* equipment{};
    static inline std::uint64_t revision{};
    static inline std::mutex gate;
    static inline thread_local const Data* ownUpdate{};

    static auto table(Node* node) {
        return std::atomic_ref<Address>(*reinterpret_cast<Address*>(node));
    }
    static Address replacement() { return reinterpret_cast<Address>(local.data()+1); }

    static void before(Node* node, const Data& data) {
        if (&data == ownUpdate) return;
        // Не чекаємо на задачі SKSE в робочому потоці гри. Власник
        // завершує запис поточної пози та сам оновлює її в цьому випадку.
        std::unique_lock lock(gate,std::try_to_lock);
        if (!lock || node!=anchor || !rig || equipment->load()!=revision) return;
        rig->beforeWorld(*node);
    }

    template<unsigned I>
    static void downward(Node* node, Data& data, std::uint32_t arg) {
        before(node,data);
        down[I](node,data,arg);
    }
    static void transform(Node* node, Data& data) {
        before(node,data);
        bounds(node,data);
    }

public:
    // Один раз до першої прив'язки. Обробники живуть увесь час роботи DLL,
    // тому навіть уже розпочатий прохід завжди дійде до функції рушія.
    static bool prepare(Node& node, Address address, Address start, std::size_t bytes) {
        // До читання RTTI та методів перевіряємо точний тип і межі .rdata.
        // Змінену іншим модом таблицю вдруге не підміняємо старою копією.
        if (!start || address<=start || address%alignof(Address) ||
            bytes<sizeof(local) || address-start<sizeof(Address) ||
            address-start>bytes-size*sizeof(Address) || table(&node).load()!=address) return false;
        auto* v = reinterpret_cast<const Address*>(address);
        if (original && original!=address) return false;
        for (unsigned i=0; i<=size; ++i) {
            const auto entry=(v-1)[i];
            if (!entry || (original && snapshot[i]!=entry)) return false;
        }
        if (original) return true;
        for (unsigned i=0; i<=size; ++i) snapshot[i]=(v-1)[i];
        local=snapshot;
        for (unsigned i=0; i<3; ++i) down[i]=reinterpret_cast<Down>(v[0x2C+i]);
        bounds=reinterpret_cast<Bounds>(v[0x31]);
        local[1+0x2C]=reinterpret_cast<Address>(&downward<0>);
        local[1+0x2D]=reinterpret_cast<Address>(&downward<1>);
        local[1+0x2E]=reinterpret_cast<Address>(&downward<2>);
        local[1+0x31]=reinterpret_cast<Address>(&transform);
        original=address;
        return true;
    }

    static bool attach(Node& node, Rig& value, const std::atomic_uint64_t& serial, std::uint64_t expected) {
        std::lock_guard lock(gate);
        Address from=original;
        if (!from || anchor || serial.load()!=expected ||
            !table(&node).compare_exchange_strong(from,replacement())) return false;
        rig=&value;
        equipment=&serial;
        revision=expected;
        anchor=&node;
        return true;
    }
    static void detach(Rig& value) {
        std::lock_guard lock(gate);
        if (rig!=&value) return;
        auto from=replacement();
        // Якщо інший мод перебрав вузол, не перезаписуємо його таблицю.
        table(anchor).compare_exchange_strong(from,original);
        anchor=nullptr;
        rig=nullptr;
        equipment=nullptr;
    }
    static auto lockPose() { return std::unique_lock(gate); }

    struct ManualUpdate {
        const Data* previous{ownUpdate};
        explicit ManualUpdate(const Data& data) { ownUpdate=&data; }
        ~ManualUpdate() { ownUpdate=previous; }
    };
};
}
