#pragma once
// GDM-8341 Official User Manual Rev. D pp. 27-28, 49, 76-83, 103, 144-145.
// Hierarchical front-panel MENU state machine for GDM-8341 (strictly omits
// GDM-8342-only TEMP, USBSTO, and GPIB menus).
#include "lab_circuit.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace lab {

class GdmMenuPanel {
public:
    enum class Category { System = 0, Meas = 1, Io = 2 };
    enum class Level { Closed = 0, CategoryList = 1, ItemList = 2, EditValue = 3 };

    bool open() const { return level_ != Level::Closed; }
    Level level() const { return level_; }
    Category category() const { return category_; }
    int itemIndex() const { return itemIndex_; }
    bool factoryResetPending() const { return factoryResetRequested_; }
    void clearFactoryResetFlag() { factoryResetRequested_ = false; }
    std::string requestedModeSwitch() const { return requestedModeSwitch_; }
    void clearRequestedModeSwitch() { requestedModeSwitch_.clear(); }

    void toggle() {
        if (open()) close();
        else {
            level_ = Level::CategoryList;
            category_ = Category::System;
            itemIndex_ = 0;
            editConfirm_ = false;
            factoryResetRequested_ = false;
            requestedModeSwitch_.clear();
        }
    }

    void close() {
        level_ = Level::Closed;
        editConfirm_ = false;
    }

    // SHIFT/EXIT steps up one menu level or closes from top level.
    void exitLevel() {
        if (level_ == Level::EditValue) level_ = Level::ItemList;
        else if (level_ == Level::ItemList) level_ = Level::CategoryList;
        else close();
    }

    // Rev. D pp. 27-28: horizontal arrows stay on the same level. In
    // the CONT editor they select a digit and never commit the preview.
    void moveHorizontal(int dir, DmmState& d) {
        if (!open() || !dir) return;
        const int step = dir > 0 ? 1 : -1;
        if (level_ == Level::CategoryList) {
            category_ = static_cast<Category>((static_cast<int>(category_) + step + 3) % 3);
            itemIndex_ = 0;
        } else if (level_ == Level::ItemList) {
            const int count = itemCount(category_);
            itemIndex_ = (itemIndex_ + step + count) % count;
        } else if (editingContinuity()) {
            contDigit_ = (contDigit_ + step + 4) % 4;
        } else if (dir < 0) {
            exitLevel();
        } else {
            enter(d);
        }
    }

    // RANGE UP (+1) ascends and RANGE DOWN (-1) descends until editing.
    void moveVertical(int dir, DmmState& d) {
        if (!open() || !dir) return;
        const int step = dir > 0 ? 1 : -1;
        if (level_ != Level::EditValue) {
            if (step < 0) enter(d);
            else exitLevel();
            return;
        }
        // Level::EditValue
        if (category_ == Category::System) {
            if (itemIndex_ == 0) { // BEEP: PASS / FAIL / OFF
                static constexpr std::array<const char*, 3> kBeep = {"PASS", "FAIL", "OFF"};
                int idx = 0;
                for (int i = 0; i < 3; ++i) if (d.beepMode == kBeep[i]) idx = i;
                d.beepMode = kBeep[(idx + (step > 0 ? 1 : 2)) % 3];
            } else if (itemIndex_ == 1) { // LIGHT: 1..5
                d.vfdLight = std::clamp(d.vfdLight + step, 1, 5);
            } else if (itemIndex_ == 4) { // LANG: NORM / COMP
                d.scpiLang = (d.scpiLang == "COMP") ? "NORM" : "COMP";
            } else if (itemIndex_ == 5) { // FACTORY: NO / YES
                editConfirm_ = !editConfirm_;
            }
        } else if (category_ == Category::Meas) {
            if (itemIndex_ == 0) { // CONT: change only the selected decimal digit.
                static constexpr std::array<int, 4> place{1000, 100, 10, 1};
                const int unit = place[contDigit_];
                const int digit = (contDraft_ / unit) % 10;
                const int next = contDraft_ + step * unit;
                if (digit + step >= 0 && digit + step <= 9 && next <= 1000)
                    contDraft_ = next;
            } else if (itemIndex_ == 2) { // INPUT R: 10M / >10G
                d.highInputZ = !d.highInputZ;
            } else if (itemIndex_ == 1) { // INJACK: VOLT / 500mA / 10A
                static constexpr std::array<const char*, 3> kJacks = {"VOLT", "500mA", "10A"};
                int idx = 0;
                for (int i = 0; i < 3; ++i) if (d.freqInJack == kJacks[i]) idx = i;
                d.freqInJack = kJacks[(idx + (step > 0 ? 1 : 2)) % 3];
            } else if (itemIndex_ == 3) { // DC+AC: DCACV / DCACI
                dcacCurrentChoice_ = !dcacCurrentChoice_;
            }
        } else if (category_ == Category::Io) {
            if (itemIndex_ == 0) { // USB baud
                static constexpr std::array<int, 5> kBauds = {9600, 19200, 38400, 57600, 115200};
                int idx = 4;
                for (int i = 0; i < 5; ++i) if (d.usbBaud == kBauds[i]) idx = i;
                d.usbBaud = kBauds[(idx + (step > 0 ? 1 : 4)) % 5];
            } else if (itemIndex_ == 1) { // LOCAL / REMOTE
                d.remoteMode = !d.remoteMode;
            }
        }
    }

    // AUTO / ENTER enters submenu or commits active option.
    void enter(DmmState& d) {
        if (!open()) return;
        if (level_ == Level::CategoryList) {
            level_ = Level::ItemList;
            itemIndex_ = 0;
            return;
        }
        if (level_ == Level::ItemList) {
            if (category_ == Category::System && (itemIndex_ == 2 || itemIndex_ == 3)) {
                // VER / S/N are read-only info views; stay on ItemList showing value.
                return;
            }
            editConfirm_ = false;
            if (category_ == Category::Meas && itemIndex_ == 0) {
                // Only the draft is edited; EXIT, MENU and power-off discard it.
                contDraft_ = thresholdForPanel(d.contThresholdOhms);
                contDigit_ = 3;
            }
            level_ = Level::EditValue;
            return;
        }
        // Level::EditValue -> confirm
        if (editingContinuity()) d.contThresholdOhms = contDraft_;
        if (category_ == Category::System && itemIndex_ == 5 && editConfirm_) {
            factoryResetRequested_ = true;
            close();
            return;
        }
        if (category_ == Category::Meas && itemIndex_ == 3) {
            requestedModeSwitch_ = dcacCurrentChoice_ ? "DCACI" : "DCACV";
            close();
            return;
        }
        level_ = Level::ItemList;
    }

    std::string primaryText() const {
        if (!open()) return "";
        if (level_ == Level::CategoryList) {
            switch (category_) {
            case Category::System: return "SYS";
            case Category::Meas:   return "MEAS";
            case Category::Io:     return "I-O";
            }
        }
        if (category_ == Category::System) {
            static constexpr std::array<const char*, 6> kItems = {"BEEP", "LIGHT", "VER", "S-N", "LANG", "FACT"};
            return kItems[static_cast<std::size_t>(std::clamp(itemIndex_, 0, 5))];
        }
        if (category_ == Category::Meas) {
            if (editingContinuity()) return "CNT:" + thresholdDigits(contDraft_) + " Ω";
            static constexpr std::array<const char*, 4> kItems = {"CONT", "INJCK", "INP-R", "DC+AC"};
            return kItems[static_cast<std::size_t>(std::clamp(itemIndex_, 0, 3))];
        }
        static constexpr std::array<const char*, 2> kIo = {"USB", "RMT"};
        return kIo[static_cast<std::size_t>(std::clamp(itemIndex_, 0, 1))];
    }

    std::string secondaryText(const DmmState& d) const {
        if (!open()) return "";
        if (level_ == Level::CategoryList) return "MENU";
        if (category_ == Category::System) {
            switch (itemIndex_) {
            case 0: return d.beepMode;
            case 1: return std::to_string(d.vfdLight);
            case 2: return "1.08";
            case 3: return "8341";
            case 4: return d.scpiLang;
            case 5: return editConfirm_ ? "YES" : "NO";
            }
        } else if (category_ == Category::Meas) {
            switch (itemIndex_) {
            case 0: return editingContinuity() ? "CONT" : thresholdDigits(thresholdForPanel(d.contThresholdOhms)) + " Ω";
            case 1: return d.freqInJack == "500mA" ? "0.5A" : (d.freqInJack == "10A" ? "10A" : "VOLT");
            case 2: return d.highInputZ ? "10G" : "10M";
            case 3: return dcacCurrentChoice_ ? "DCACI" : "DCACV";
            }
        } else if (category_ == Category::Io) {
            if (itemIndex_ == 0) return std::to_string(d.usbBaud);
            return d.remoteMode ? "RMT" : "LOC";
        }
        return "";
    }

    std::string statusSummary(const DmmState& d) const {
        if (!open()) return "GDM MENU cerrado";
        std::string cat = category_ == Category::System ? "SYSTEM" : (category_ == Category::Meas ? "MEAS" : "I/O");
        if (level_ == Level::CategoryList)
            return "GDM MENU: " + cat + " · ←→ elegir · ↓/Enter entrar · SHIFT salir";
        if (editingContinuity()) {
            auto digits = thresholdDigits(contDraft_);
            digits.insert(contDigit_ + 1, "]");
            digits.insert(contDigit_, "[");
            return "CONT " + digits + " Ω · ←→ dígito · ↑↓ valor · Enter OK · EXIT cancelar";
        }
        std::string item = primaryText() + " = " + secondaryText(d);
        if (level_ == Level::EditValue)
            return "GDM MENU [" + cat + "] Editar " + item + " · ↑↓ cambiar · Enter guardar";
        return "GDM [" + cat + "] " + item + " · ←→ elegir · ↓/Enter editar · ↑ volver";
    }

private:
    bool editingContinuity() const {
        return level_ == Level::EditValue && category_ == Category::Meas && itemIndex_ == 0;
    }
    static int thresholdForPanel(double ohms) {
        if (!std::isfinite(ohms)) return 10;
        return static_cast<int>(std::lround(std::clamp(ohms, 0.0, 1000.0)));
    }
    static std::string thresholdDigits(int ohms) {
        auto digits = std::to_string(ohms);
        return std::string(4 - digits.size(), '0') + digits;
    }
    static int itemCount(Category c) {
        if (c == Category::System) return 6;
        if (c == Category::Meas) return 4;
        return 2;
    }

    Level level_ = Level::Closed;
    Category category_ = Category::System;
    int itemIndex_ = 0;
    int contDraft_ = 10;
    int contDigit_ = 3;
    bool editConfirm_ = false;
    bool factoryResetRequested_ = false;
    bool dcacCurrentChoice_ = false;
    std::string requestedModeSwitch_;
};

} // namespace lab
