// Kommandozeilen-Testtreiber fuer ParlioDiscovery:
//   parlio_find_test            listet alle Boards und die Adresse, die die GUI eintragen wuerde
#include "../ParlioDiscovery.h"
#include <cstdio>

int main() {
    for (const parlio::Device& d : parlio::discover()) {
        std::printf("board %s port %d:", d.name.c_str(), d.controlPort);
        for (const std::string& ip : d.ips) std::printf(" %s", ip.c_str());
        std::printf("\n");
    }
    std::string ip, name;
    if (!parlio::find_first(ip, name)) { std::printf("nothing found\n"); return 1; }
    std::printf("first %s %s\n", name.c_str(), ip.c_str());
    return 0;
}
