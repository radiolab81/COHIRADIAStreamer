#ifndef PARLIOCONTROL_H
#define PARLIOCONTROL_H

// Betriebsmodus von parlioSDR (ESP32-P4) ueber den Steuerport (Port 5000).
//
//   "mode"      -> "mode raw" | "mode duc"     Abfrage
//   "mode duc"  -> "mode duc"                  der ESP32 mischt die I/Q-Daten selbst hoch
//                                              (Software-DUC, ersetzt den FPGA)
//   "mode raw"  -> "mode raw"                  Daten werden 1:1 an den DAC durchgereicht
//                                              (fertige RF-Samples, oder I/Q mit In-Band-Signaling
//                                              fuer einen echten FPGA hinter dem ESP32)
//
// Ein Moduswechsel beendet eine laufende Datenverbindung (kick_data_client in der Firmware) und
// ist wirkungslos, wenn der Modus schon gesetzt ist. Er muss daher VOR dem connect() auf den
// Datenport erfolgen. Die Antwort kommt erst nach vollzogenem Wechsel ("mode raw" kann bis zu 3 s
// dauern, wenn eine DUC-Sitzung erst enden muss).
//
// Geraete ohne Modi (smiSDR am Raspberry Pi, osmo-fl2k ueber socat ...) beantworten "mode" nicht:
// sie werden unveraendert behandelt (Mode::None).
//
// Reines POSIX/C++17, keine Qt-Abhaengigkeit.

#include <string>

namespace parlio {

enum class Mode { None, Raw, Duc };          // None: das Geraet kennt keine Betriebsmodi

// Welcher DUC im I/Q-Modus hochmischt
enum class DucChoice { Auto = 0,             // Soft-DUC des ESP32, falls das Geraet Modi kennt, sonst FPGA
                       Soft = 1,             // Soft-DUC des ESP32 erzwingen (Fehler, wenn nicht vorhanden)
                       Fpga = 2 };           // In-Band-Signaling durchreichen (echter FPGA / smiSDR)

struct Reply {
    bool reachable = false;                  // Steuerport war erreichbar
    std::string text;                        // erste Antwortzeile ohne Zeilenende, "" wenn keine kam
};

struct Plan {
    bool ok = true;
    bool softDuc = false;                    // true: der ESP32 mischt hoch -> width/rate entfallen
    Mode before = Mode::None;                // Modus des Geraets vor dem Eingriff
    std::string error;                       // Meldung fuer den Benutzer, wenn !ok
};

// Ein Befehl pro kurzer Verbindung. Wartet bis zu replyTimeoutMs auf eine Antwortzeile.
Reply request(const std::string& ip, int port, const std::string& command, int replyTimeoutMs);

// false: Steuerport nicht erreichbar. mode == None: keine (verstaendliche) Antwort.
bool query_mode(const std::string& ip, int port, Mode& mode);

// Wechselt den Modus und wartet auf die Bestaetigung. false + error bei Misserfolg.
bool switch_mode(const std::string& ip, int port, Mode wanted, std::string& error);

// Bringt das Geraet in den Modus, der zur gewaehlten Engine passt (VOR dem Datenport aufrufen):
//   iqEngine == false: fertige RF-Samples          -> "mode raw", falls das Geraet im DUC-Modus ist
//   iqEngine == true : I/Q mit In-Band-Signaling   -> DucChoice::Auto/Soft: "mode duc"
//                                                     DucChoice::Fpga:       "mode raw"
// Ein nicht erreichbarer Steuerport ist kein Fehler (Geraete ohne Steuerport, z. B. socat), es sei
// denn, der Soft-DUC wurde ausdruecklich verlangt.
Plan prepare(const std::string& ip, int port, bool iqEngine, DucChoice choice);

} // namespace parlio

#endif // PARLIOCONTROL_H
