// Тест тільки ініціалізації готової DLL. Не надсилаємо kDataLoaded:
// у стендовому процесі немає сцени, гравця чи ігрових служб.
#include <Windows.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <SKSE/Impl/Stubs.h>

using namespace SKSE::detail;
unsigned registrations{};
bool tasksAvailable{};

bool listen(SKSE::PluginHandle handle, const char* sender, void* fn) {
    if (handle!=12 || !sender || std::strcmp(sender,"SKSE") || !fn) return false;
    ++registrations;
    return true;
}
void* query(std::uint32_t id) {
    static SKSETaskInterface tasks{1};
    static SKSEMessagingInterface messaging{1,listen,nullptr,
        [](std::uint32_t)->void* { return nullptr; }};
    if (id==4 && tasksAvailable) return &tasks;
    if (id==5) return &messaging;
    return nullptr;
}
int main(int argc, char** argv) {
    if (argc!=3) return 2;
    const auto runtime=static_cast<std::uint32_t>(std::strtoul(argv[1],nullptr,10));
    const bool positive=std::strcmp(argv[2],"ok")==0;
    tasksAvailable=std::strcmp(argv[2],"no-task")!=0;
    SKSEInterface api{0x02020060,runtime,0,0,query,[]{return 12u;},[]{return 1u;},nullptr};
    const auto plugin=LoadLibraryW(L".\\AnimatedHelmets.dll");
    if (!plugin) return 3;
    using Load=bool (*)(const SKSEInterface*);
    const auto load=reinterpret_cast<Load>(GetProcAddress(plugin,"SKSEPlugin_Load"));
    if (!load || load(&api)!=positive) return 4;
    return registrations==unsigned(positive) ? 0 : 5;
}
