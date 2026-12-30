// The instruments found in the search paths: what the menu lists and the "instrument" state
// names (by directory name, never by position, so a rescan changes nothing else).
#pragma once
#include "PluginKind.hpp"
#include "dussek.h"

#include <memory>
#include <map>
#include <string>
#include <vector>

namespace pe {

/// One instrument directory found in the search paths.
struct InstrumentEntry {
    std::string id;    // the directory's name (the "instrument" state)
    std::string dir;   // its full path
    std::string name;  // the menu's name (the id without a menu block)
    std::string group; // the menu's group ("Other" without a menu block)
    bool hidden = false;
    PeInstrumentInfo info {};
    /// the menu block's label for a parameter symbol (nullptr: none)
    const PeLabel* label(const char* symbol) const;
};

/// whose an instrument is: Weidinger's the brass (an export's `brass` block), Dussek's every other
bool ofKind(const InstrumentEntry& e, PluginKind k);
/// the plugin the scan's messages name ("Weidinger: …"): each plugin's binary holds its own copy of this code
/// (the symbols are hidden), so the target sets it once (PianoPlugin, the window, the standalone's CLI); Dussek by default
void setMessagesPlugin(PluginKind k);

/// The instruments found, in menu order (hidden ones kept, for a session that names one): every kind's, each
/// plugin seeing its own (each plugin's binary scans for itself: its own copy of this code).
class Catalog {
public:
    /// the search paths, in precedence order: $DUSSEK_INSTRUMENTS, <resources>/instruments, the
    /// standalone's own folder's instruments (pe::portableFolder: an unpacked archive), the
    /// system folders' instruments (pe::systemDataDirs: an installer's), those the bundle's place
    /// implies (pe::bundleDataDirs) and a sandbox's real ones (pe::sandboxDataDirs), the user data folder's
    /// instruments (pe::dataDirs: ~/.local/share/dussek/instruments on Linux), then its snapshots
    /// folder (proto/snapshot.py); unset ones left out, each folder once (its first place)
    static std::vector<std::string> searchPaths(const char* resources);
    /// every subdirectory with an instrument.json (that the engine's report accepts) and a data.bin
    /// (present); an id seen in an earlier path shadows later ones; rejected files are left out
    /// (one stderr line each)
    static Catalog scan(const std::vector<std::string>& paths);
    /// directory `id` under `path` as an entry (the scan's test: a plain name, both files, the
    /// report); false with a message when the files are there but the report rejects them, false
    /// with none when it is no instrument directory
    static bool entryAt(const std::string& path, const std::string& id, InstrumentEntry& out, std::string& message);
    /// an instrument directory kept anywhere (`id` its absolute path: the "instrument" state of one
    /// opened from a folder) as an entry, made on first use and kept for the process (the same
    /// pointer every time); nullptr when it is none
    static const InstrumentEntry* outside(const std::string& id);
    /// why a folder is no instrument, in words for the window (empty: it is one): no instrument.json, no data.bin
    /// beside it, or the engine's reason
    static std::string whyNot(const std::string& dir);
    /// the aliases an instrument folder declares (its aliases.txt: "old-id new-id" per line, `#`
    /// comments): a renamed or removed instrument's saved sessions find its successor
    static std::map<std::string, std::string> aliasesIn(const std::string& path);
    /// `id`, then the ids its aliases lead to (up to 8 hops; a cycle ends it), in order
    static std::vector<std::string> aliasChain(const std::map<std::string, std::string>& aliases, const std::string& id);

    /// the plugin's entry of a listed id, else of the first listed id its aliases lead to (a real folder
    /// wins over an alias), else of an absolute path (`outside`); the other plugin's: nullptr
    const InstrumentEntry* find(const std::string& id, PluginKind k) const;
    /// the plugin's listed entries (not hidden), in menu order
    std::vector<const InstrumentEntry*> menu(PluginKind k) const;
    /// the groups of the plugin's listed entries, in menu order
    std::vector<std::string> groups(PluginKind k) const;
    /// the plugin's default choice: the listed entry its menu block marks "first", else its first listed (nullptr: none found)
    const InstrumentEntry* first(PluginKind k) const;
    /// one line per problem the scan found (shadowed, rejected), as printed
    const std::vector<std::string>& messages() const { return fMessages; }
    /// the folders scanned, in order (searchPaths' answer, for the window's "looked in")
    const std::vector<std::string>& paths() const { return fPaths; }

private:
    std::vector<InstrumentEntry> fEntries; // menu order
    std::vector<std::string> fPaths;
    std::map<std::string, std::string> fAliases; // old id → new (the first path's wins)
    std::vector<std::string> fMessages;
};

using CatalogPtr = std::shared_ptr<const Catalog>;
/// the process-wide catalog, scanned on the first call (thread-safe)
CatalogPtr sharedCatalog(const char* resources);
/// scans anew and replaces the shared catalog (holders of the old one keep it); unused so far
CatalogPtr rescanCatalog(const char* resources);

/// The chosen instrument: the state's id and its entry (nullptr: missing).
struct Choice {
    std::string id;
    const InstrumentEntry* entry = nullptr;
};
/// the state's value as a choice: empty → the plugin's first; an id not found (or the other plugin's) stays,
/// entry nullptr
Choice choose(const Catalog& c, const std::string& state, PluginKind k);

/// `dussek list`: a line per instrument in the menu's order, "<id>\t<group>\t<name>\t<folder>\n",
/// then the scan's messages as "# <message>\n"; empty without instruments and messages
std::string listingText(const Catalog& c, PluginKind k);

/// the other plugin's name when it holds `id` (a saved session's, a preset's or a folder's path), else empty
std::string otherPluginOf(const Catalog& c, const std::string& id, PluginKind k);
/// the other plugin's name when `path` (absolute or relative) is an instrument folder of its, else empty (the
/// standalone's `render` refuses it)
std::string otherPluginsFolder(const std::string& path, PluginKind k);
/// the instrument row's text when the plugin finds none of its instruments
inline constexpr const char* kNoInstrumentsTitle = "No instruments found";
/// the instrument row's text for an id the plugin does not have: kNoInstrumentsTitle when it has none at all,
/// "Weidinger's: trumpet", else "Missing: <id>"
std::string missingLabel(const Catalog& c, const std::string& id, PluginKind k);
/// why the menu is empty, for the row's tooltip and stderr: "Looked in:", the folders scanned (one per line,
/// snapshots left out), then what to do
std::string noInstrumentsText(const Catalog& c);

} // namespace pe
