#include "DayStore.hpp"

#include "Log.hpp"

namespace {
constexpr const char* keys[] = {"day0", "day1"};
}

bool DayStore::open() {
    if (opened_) return true;
    opened_ = storage_.begin(cfg::Simulation ? "pv-sim" : "pv-dashboard", false);
    error_ = !opened_;
    if (!opened_) logMessage("[NVS] Namensraum nicht verfügbar\n");
    return opened_;
}

bool DayStore::load(DayRecord& day) {
    if (!open()) return false;
    bool brokenSlot = false;
    JournalSlot selected{};
    for (int i = 0; i < 2; ++i) {
        if (!storage_.isKey(keys[i])) continue;
        JournalSlot candidate{};
        if (storage_.getBytesLength(keys[i]) != sizeof(candidate) ||
            storage_.getBytes(keys[i], &candidate, sizeof(candidate)) != sizeof(candidate)) {
            brokenSlot = true;
            continue;
        }
        if (candidate.fingerprint != fingerprint_) continue;
        if (!validSlot(candidate, fingerprint_)) {
            brokenSlot = true;
            continue;
        }
        if (current_ < 0 || newerSequence(candidate.sequence, selected.sequence)) {
            selected = candidate;
            current_ = i;
        }
    }

    error_ = brokenSlot;
    if (current_ < 0) {
        logMessage("[NVS] %s\n", error_ ? "Kein gültiger Speicherstand" : "Neuer Tagesdatensatz");
        return false;
    }
    sequence_ = selected.sequence;
    day = selected.record;
    logMessage("[NVS] Tag %ld geladen (Slot %d%s)\n", static_cast<long>(day.day.key), current_,
               error_ ? ", beschädigte Kopie" : "");
    return true;
}

bool DayStore::write(const DayRecord& day) {
    if (!open()) return false;
    const int next = current_ == 0 ? 1 : 0;
    const JournalSlot slot = sealRecord(day, fingerprint_, sequence_ + 1);
    if (!validSlot(slot, fingerprint_) || storage_.putBytes(keys[next], &slot, sizeof(slot)) != sizeof(slot)) {
        error_ = true;
        logMessage("[NVS] Schreiben auf Slot %d fehlgeschlagen\n", next);
        return false;
    }

    current_ = next;
    sequence_ = slot.sequence;
    error_ = false;
    logMessage("[NVS] Tag %ld gespeichert (Slot %d)\n", static_cast<long>(day.day.key), next);
    return true;
}
