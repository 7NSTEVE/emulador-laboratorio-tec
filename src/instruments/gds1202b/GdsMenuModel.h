#pragma once
// Data-driven state machine for the GW Instek GDS-1202B (V1.32) front-panel menu system.
// Loads derived atlas data from data/gds1202b/menu_atlas.json (zero vendor binaries/bitmaps)
// and drives GdsSettings + GdsScpi with exact GDS-1202B parity (including "Not supported for
// this model!" popups on Option/Search/Arrows/Set-Clear and 2-ch EXT trigger constraints).

#include "GdsScpi.h"
#include "GdsSettings.h"

#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gds1202b {

struct MenuSlotView {
    int slot = 0;            // 1..7 (bottom) or 1..5 (side)
    std::string key;         // "f1".."f7" or "side1".."side5"
    std::string label;
    bool active = false;
};

struct InlineCycleStep {
    int step = 0;
    std::string slotLabel;
    std::map<std::string, std::pair<std::string, std::string>> scpiChangesFromParent;
};

struct MenuEdge {
    std::string action;      // "f1".."f7", "side1".."side5", "help", ...
    std::string slotLabel;
    std::string to;          // target node id, "CLOSED", or "CAPPED"
    std::string kind;        // "inline_cycle", "open_submenu", "menu_switch", "submenu_page", "side_select", "modal_guarded", "noop", "close"
    std::map<std::string, std::pair<std::string, std::string>> scpiChanges;
    std::map<std::string, std::pair<std::string, std::string>> variableCw;
    std::map<std::string, std::pair<std::string, std::string>> variableCcw;
};

struct MenuNode {
    std::string id;
    std::string root;
    std::string nodeRole;    // "bottom_menu" or "side_menu"
    std::vector<std::string> path;
    bool bottomOpen = false;
    bool sideOpen = false;
    std::string bottomHash;
    std::string sideHash;
    std::string menuHash;
    std::string sideHeader;
    std::vector<MenuSlotView> bottomSlots;
    std::vector<MenuSlotView> sideSlots;
    std::map<std::string, std::string> scpiDiffFromDefault;
    std::vector<MenuEdge> edges;
    std::map<std::string, std::vector<InlineCycleStep>> inlineCycles;
    std::map<std::string, std::pair<std::string, std::string>> variableCw;
    std::map<std::string, std::pair<std::string, std::string>> variableCcw;
};

struct ActionFeedback {
    bool handled = false;
    bool supportedOn1202B = true;
    bool menuChanged = false;
    bool settingsChanged = false;
    bool requestedAutoset = false;
    bool requestedForceTrig = false;
    bool requestedTrig50 = false;
    bool requestedHardcopy = false;
    std::string currentNodeId;
    std::string popupMessage;
    std::string statusMessage;
};

struct AtlasWalkResult {
    size_t totalRoots = 0;
    size_t totalNodes = 0;
    size_t reachableNodes = 0;
    size_t totalEdges = 0;
    size_t matchedEdges = 0;
    size_t inlineStepsVerified = 0;
    std::vector<std::string> divergences;
};

class GdsMenuModel {
public:
    GdsMenuModel();

    bool loadAtlasFile(const std::string& jsonPath, std::string* outError = nullptr);
    bool loadAtlasFromJson(std::string_view jsonText, std::string* outError = nullptr);
    bool isAtlasLoaded() const { return !m_nodes.empty(); }

    size_t nodeCount() const { return m_nodes.size(); }
    size_t rootCount() const { return m_roots.size(); }
    size_t edgeCount() const;
    std::vector<std::string> rootNames() const;
    const MenuNode* findNode(const std::string& id) const;
    const MenuNode* currentNode() const;
    AtlasWalkResult verifyAllAtlasEdges() const;

    // Normalize any control alias ("GDS_BTN_CH1", "ch1", "GDS_SK_F1", "f1", "GDS_SIDE_1", "side1", ...)
    static std::string canonicalKey(std::string_view token);
    static std::string canonicalEncoder(std::string_view token);
    static std::string canonicalKnobPush(std::string_view token);

    // Front-panel actions
    ActionFeedback pressKey(std::string_view keyToken);
    ActionFeedback turnEncoder(std::string_view encoderToken, int deltaSteps);
    ActionFeedback pushKnob(std::string_view knobToken);
    void resetDefault();
    void closeMenu();

    // Direct SCPI interface (shared state with front-panel model)
    ScpiResult executeScpi(std::string_view cmd);
    void setTraceProvider(GdsScpi::TraceProvider provider) { m_scpi.setTraceProvider(std::move(provider)); }

    // State accessors
    GdsSettings& settings() { return m_settings; }
    const GdsSettings& settings() const { return m_settings; }
    const GdsScpi& scpi() const { return m_scpi; }

    bool isMenuOpen() const { return !m_currentNodeId.empty(); }
    bool isSideMenuOpen() const;
    const std::string& currentNodeId() const { return m_currentNodeId; }
    const std::string& currentRoot() const { return m_currentRoot; }
    const std::string& popupMessage() const { return m_popupMessage; }
    void clearPopup() { m_popupMessage.clear(); }

    std::string sideHeader() const;
    std::vector<MenuSlotView> bottomSlots() const;
    std::vector<MenuSlotView> sideSlots() const;

    // UI menu language (English default matching TEC bench; optional Spanish via Utility->Language or :SYST:LANG)
    std::string language() const;
    bool isSpanish() const;
    void setLanguage(std::string_view lang);
    static std::string translateUiLabel(std::string_view text, bool spanish);

private:
    void applyScpiPairs(const std::map<std::string, std::pair<std::string, std::string>>& changes, bool useNewVal);
    void applyDynamicCycleLabel(std::vector<MenuSlotView>& slotViews) const;

    GdsSettings m_settings;
    GdsScpi m_scpi;

    std::unordered_map<std::string, std::string> m_roots; // rootName -> rootNodeId
    std::unordered_map<std::string, MenuNode> m_nodes;
    std::vector<std::string> m_nodeOrder;

    std::string m_currentNodeId;
    std::string m_currentRoot;
    std::string m_lastSideAction;
    std::map<std::string, int> m_cyclePos; // "nodeId|f1" -> current step index (0 = parent/initial)
    std::string m_popupMessage;
};

} // namespace gds1202b
