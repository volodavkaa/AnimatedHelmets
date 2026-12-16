// Реальні таблиці адрес, змодельовані версії гри, без викликів рушія.
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <fstream>
#include <iostream>
#include "../src/Versions.h"

int wmain(int argc, wchar_t** argv) {
    using DB = REL::IDDatabase;
    using REL::Module;
    if (argc!=2 || helmets::runtimes.size()!=8) return 1;
    for (const auto& version : helmets::runtimes) {
        const bool se=version==SKSE::RUNTIME_SSE_1_5_97;
        const bool newer=version[1]==7;
        if (!Module::mock(version) || !helmets::supports(version) ||
            Module::IsSE()!=se || Module::IsAE()==se) return 2;
        const auto path=std::filesystem::path(argv[1])/Module::AddressLibraryFileName(version);
        std::ifstream file(path,std::ios::binary);
        std::uint32_t header[5]{};
        if (!file.read(reinterpret_cast<char*>(header),sizeof header)) return 3;
        for (int i=0;i<4;++i) if (header[i+1]!=version[i]) return 4;
        if (se ? header[0]!=1 : (header[0]!=2 && header[0]!=5)) return 5;
        if (!DB::inject(path.wstring(),se ? DB::Format::SSEv1 : DB::Format::SSEv2)) return 6;
        const auto cell=RE::PlayerCharacter::PlayerOffset(0x2D0,0x2D8,0x2E8);
        if (cell!=(se ? 0x2D0 : newer ? 0x2E0 : 0x2D8)) return 7;
        const auto table=RE::VTABLE_NiNode[0].offset();
        if (!table || table%8 || table!=DB::get().id2offset(se ? 285992 : 237098)) return 8;
        const std::size_t services[]{
            RE::Offset::BSInputDeviceManager::Singleton.offset(),
            RE::Offset::ControlMap::Singleton.offset(),
            RE::Offset::TESDataHandler::Singleton.offset(),
            RE::Offset::UI::Singleton.offset(),
            RE::Offset::PlayerCharacter::Singleton.offset(),
            RE::Offset::PlayerCamera::Singleton.offset(),
            RE::Offset::NiAVObject::Update.offset(),
            RE::Offset::NiNode::Ctor.offset(),
            RE::Offset::DebugNotification.offset(),
            REL::RelocationID(14108,14298).offset(), // ScriptEventSourceHolder
            REL::RelocationID(74040,75782).offset(), // BSModelDB::Demand
            REL::RelocationID(68835,70187).offset(), // NiAVObject::Clone
            REL::RelocationID(19385,19812).offset(), // GetCurrentLocation
            REL::RelocationID(18474,18905).offset(), // GetLocation
            REL::RelocationID(36259,37243).offset()  // IsInMidair
        };
        if (std::ranges::find(services,0)!=std::end(services)) return 9;
        std::cout << "PASS " << version.string(".") << " library=" << header[0]
                  << " services=" << std::size(services) << " cell=" << cell
                  << " NiNode=" << table << std::endl;
        DB::reset();
        Module::reset();
    }
    return 0;
}
