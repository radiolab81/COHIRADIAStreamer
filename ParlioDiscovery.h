#ifndef PARLIODISCOVERY_H
#define PARLIODISCOVERY_H

// Sucht parlioSDR-Boards per mDNS (Dienst _parliosdr._tcp.local) auf allen IPv4-Schnittstellen,
// also auch bei Link-Local (169.254.x.x) und USB-NCM (192.168.7.x).
//
// mDNS nutzt Multicast: das Board muss im selben Netzsegment liegen, UDP 5353 darf nicht
// gesperrt sein.
//
// Reines POSIX/C++17, keine Qt- und keine Avahi-Abhaengigkeit.

#include <string>
#include <vector>

namespace parlio {

struct Device {
    std::string name;                        // parliosdr-XXXXXX
    std::vector<std::string> ips;            // Absender der Antwort zuerst, dann A-Records
    int controlPort = 5000;                  // Port aus dem SRV-Record
};

// Sammelt waitMs lang alle Antworten. Ergebnis nach Namen sortiert.
std::vector<Device> discover(int waitMs = 2000);

// Sucht und prueft den Steuerport: erste erreichbare Adresse (Boards nach Namen sortiert,
// wie im COHI-Player). false, wenn nichts Erreichbares gefunden wurde.
bool find_first(std::string& ip, std::string& name, int waitMs = 2000);

} // namespace parlio

#endif // PARLIODISCOVERY_H
