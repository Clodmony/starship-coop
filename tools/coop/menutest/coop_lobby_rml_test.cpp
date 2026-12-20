// Headless test of the RmlUi in-game lobby: loads the document from lobby_rml.cpp, checks the DOM follows the
// CoopLobbyView, and clicks a row through RmlUi's mouse path. Not part of the game build.

#include <cstdio>
#include <cstring>

#include <RmlUi/Core.h>

#include "port/coop/game/ship_color.h"
#include "port/coop/ui/lobby_rml.h"

static int gClickedRow = -1;

static void OnRow(int32_t row) {
    gClickedRow = row;
}

static int Fail(const char* what) {
    std::fprintf(stderr, "coop_lobby_rml_test: FAIL: %s\n", what);
    CoopLobbyRml_Shutdown();
    return 1;
}

static bool HasText(Rml::Element* element, const char* text) {
    return (element != nullptr) && (element->GetInnerRML() == text);
}

int main() {
    CoopLobbyView view;

    std::memset(&view, 0, sizeof(view));
    view.active = true;
    view.host = true;
    std::snprintf(view.title, sizeof(view.title), "CO-OP LOBBY");
    std::snprintf(view.status[0], sizeof(view.status[0]), "WAITING FOR PLAYERS");
    view.statusLines = 1;
    std::snprintf(view.players[0], sizeof(view.players[0]), "P1 YOU: FOX - GOLD");
    std::snprintf(view.players[1], sizeof(view.players[1]), "P2: FALCO - AZURE");
    view.ships[0] = 2;
    view.ships[1] = 4;
    view.playerLines = 2;
    view.showChoiceHeading = true;
    view.rowCount = 4;
    view.rows[0].kind = COOP_LOBBY_ROW_CHOICE;
    view.rows[0].enabled = true;
    view.rows[0].current = true;
    std::snprintf(view.rows[0].label, sizeof(view.rows[0].label), "FOX");
    view.rows[1].kind = COOP_LOBBY_ROW_CHOICE;
    view.rows[1].enabled = true;
    std::snprintf(view.rows[1].label, sizeof(view.rows[1].label), "FALCO");
    view.rows[2].kind = COOP_LOBBY_ROW_START;
    view.rows[2].enabled = false;
    std::snprintf(view.rows[2].label, sizeof(view.rows[2].label), "START THE LEVEL");
    view.rows[3].kind = COOP_LOBBY_ROW_LEAVE;
    view.rows[3].enabled = true;
    std::snprintf(view.rows[3].label, sizeof(view.rows[3].label), "LEAVE THE SESSION");
    view.selected = 0;
    std::snprintf(view.hint[0], sizeof(view.hint[0]), "WAITING FOR THE PLAYERS TO GET READY.");
    view.hintLines = 1;
    std::snprintf(view.message[0], sizeof(view.message[0]), "HOST IS READY.");
    view.messageLines = 1;
    std::snprintf(view.version, sizeof(view.version), "BUILD TEST");
    std::snprintf(view.updateHint, sizeof(view.updateHint), "UPDATES: CO-OP WINDOW - F1");

    CoopLobbyRml_Setup();
    CoopLobbyRml_SetAction(OnRow);
    Rml::Context* context = Rml::GetContext("coop-lobby");

    if (context == nullptr) {
        return Fail("context was not created");
    }
    Rml::ElementDocument* document = context->GetDocument(0);

    if (document == nullptr) {
        return Fail("document was not loaded");
    }
    CoopLobbyRml_Update(&view);
    CoopLobbyRml_Render();
    if (!HasText(document->GetElementById("title"), "CO-OP LOBBY")) {
        return Fail("title text");
    }
    if (!HasText(document->GetElementById("row-1"), "FALCO")) {
        return Fail("row 1 label");
    }
    {
        Rml::Element* controls = document->GetElementById("controls");

        if ((controls == nullptr) || (controls->GetInnerRML().find("UP DOWN MOVE") == Rml::String::npos) ||
            (controls->GetInnerRML().find("LEFT RIGHT") != Rml::String::npos) ||
            (controls->GetInnerRML().find("START GO") == Rml::String::npos)) {
            return Fail("the host's controls line does not name Up/Down move and Start, or names Left/Right off the color row");
        }
    }
    {
        CoopLobbyView shipView = view;
        Rml::Element* controls = document->GetElementById("controls");
        Rml::Element* row2 = document->GetElementById("row-2");

        shipView.rows[2].kind = COOP_LOBBY_ROW_SHIP;
        shipView.rows[2].enabled = true;
        shipView.shipScheme = 2;
        std::snprintf(shipView.rows[2].label, sizeof(shipView.rows[2].label), "SHIP COLOR: GOLD");
        shipView.selected = 2;
        CoopLobbyRml_Update(&shipView);
        CoopLobbyRml_Render();
        if ((row2 == nullptr) || !row2->IsClassSet("ship") || !row2->IsClassSet("selected")) {
            return Fail("the ship color row is not marked as the ship row");
        }
        {
            Rml::Element* preview = row2->GetFirstChild();
            int pixels = 0;
            int glass = 0;
            int body = 0;
            int trim = 0;
            const Rml::Colourb previewBg = (preview != nullptr) ? preview->GetComputedValues().background_color() : Rml::Colourb();

            if ((preview == nullptr) || !preview->IsClassSet("ship-preview") || !preview->IsClassSet("ship-preview-2")) {
                return Fail("the ship color row has no ship preview with the chosen scheme");
            }
            if ((preview->GetOffsetWidth() != 26) || (preview->GetOffsetHeight() != 18)) {
                return Fail("the ship preview is not 26 by 18 pixels");
            }
            if (previewBg.alpha != 0) {
                return Fail("the ship preview box paints a solid background under the pixels");
            }
            if (row2->GetInnerRML().find("SHIP COLOR: GOLD") == Rml::String::npos) {
                return Fail("the ship color name is not beside the preview");
            }
            for (int line = 0; line < 9; line++) {
                Rml::Element* lineEl = preview->GetChild(line);

                if ((lineEl == nullptr) || !lineEl->IsClassSet("ship-line") || (lineEl->GetNumChildren() != 13)) {
                    return Fail("the ship preview line does not have 13 pixels");
                }
                for (int col = 0; col < 13; col++) {
                    Rml::Element* px = lineEl->GetChild(col);
                    const CoopShipPx kind = CoopShipPreview_At(col, line);
                    uint8_t rgb[3];
                    const Rml::Colourb bg = (px != nullptr) ? px->GetComputedValues().background_color() : Rml::Colourb();

                    if ((px == nullptr) || !px->IsClassSet("ship-px")) {
                        return Fail("the ship preview has a pixel that is not a ship pixel");
                    }
                    pixels++;
                    if (kind == COOP_SHIP_PX_GLASS) {
                        glass++;
                    } else if (kind == COOP_SHIP_PX_BODY) {
                        body++;
                    } else if (kind == COOP_SHIP_PX_TRIM) {
                        trim++;
                    }
                    CoopShipPreview_Rgb(kind, 2, rgb);
                    if (kind == COOP_SHIP_PX_EMPTY) {
                        if (bg.alpha != 0) {
                            return Fail("an empty ship preview pixel is painted");
                        }
                    } else if ((bg.red != rgb[0]) || (bg.green != rgb[1]) || (bg.blue != rgb[2]) || (bg.alpha != 255)) {
                        return Fail("a ship preview pixel does not have its shared-grey or scheme color");
                    }
                }
            }
            if ((pixels != 117) || (glass != 1) || (body == 0) || (trim == 0)) {
                return Fail("the ship preview does not have 117 pixels, the cockpit, grey hull and colored trim");
            }
            shipView.shipScheme = 4;
            std::snprintf(shipView.rows[2].label, sizeof(shipView.rows[2].label), "SHIP COLOR: AZURE");
            CoopLobbyRml_Update(&shipView);
            CoopLobbyRml_Render();
            preview = row2->GetFirstChild();
            if ((preview == nullptr) || !preview->IsClassSet("ship-preview-4") || preview->IsClassSet("ship-preview-2")) {
                return Fail("the ship preview did not change scheme with the color");
            }
            if (row2->GetInnerRML().find("SHIP COLOR: AZURE") == Rml::String::npos) {
                return Fail("the ship color name did not change with the color");
            }
            {
                const Rml::Element* lineEl = preview->GetChild(5);
                const Rml::Element* px = (lineEl != nullptr) ? lineEl->GetChild(0) : nullptr;
                const uint8_t* azure = CoopShipColor_Rgb(4);
                const Rml::Colourb bg = (px != nullptr) ? px->GetComputedValues().background_color() : Rml::Colourb();

                if (px == nullptr) {
                    return Fail("the ship preview lost its trim pixels after the color changed");
                }
                if ((azure == nullptr) || (bg.red != azure[0]) || (bg.green != azure[1]) || (bg.blue != azure[2])) {
                    return Fail("the ship preview trim did not take the new scheme color");
                }
            }
        }
        if ((controls == nullptr) ||
            (controls->GetInnerRML().find("LEFT RIGHT CHANGE COLOR") == Rml::String::npos)) {
            return Fail("the ship color row does not show the Left/Right color controls");
        }
        CoopLobbyRml_Update(&view);
        CoopLobbyRml_Render();
    }
    if (document->GetElementById("row-4") == nullptr ||
        !document->GetElementById("row-4")->IsClassSet("hidden")) {
        return Fail("unused row is not hidden");
    }
    {
        Rml::Element* row = document->GetElementById("row-1");

        if ((row == nullptr) || row->IsClassSet("hidden")) {
            return Fail("row 1 is hidden");
        }
        const Rml::Vector2f offset = row->GetAbsoluteOffset(Rml::BoxArea::Border);
        const int x = (int) (offset.x + row->GetOffsetWidth() / 2.0f);
        const int y = (int) (offset.y + row->GetOffsetHeight() / 2.0f);

        CoopLobbyRml_MouseMove(x, y, true);
        CoopLobbyRml_MouseButton(true);
        CoopLobbyRml_MouseButton(false);
        CoopLobbyRml_Render();
    }
    if (gClickedRow != 1) {
        return Fail("mouse click on row 1 did not call the row action");
    }
    view.selected = 1;
    view.rows[0].label[0] = '\0';
    std::snprintf(view.rows[0].label, sizeof(view.rows[0].label), "FOX");
    std::snprintf(view.rows[1].label, sizeof(view.rows[1].label), "FALCO 2");
    CoopLobbyRml_Update(&view);
    CoopLobbyRml_Render();
    if (!HasText(document->GetElementById("row-1"), "FALCO 2")) {
        return Fail("label update did not reach the DOM");
    }
    {
        Rml::Element* row0 = document->GetElementById("row-0");
        Rml::Element* row1 = document->GetElementById("row-1");

        if ((row0 == nullptr) || (row1 == nullptr) || row0->IsClassSet("selected") ||
            !row1->IsClassSet("selected")) {
            return Fail("selected class did not move");
        }
    }
    CoopLobbyRml_Update(nullptr);
    CoopLobbyRml_Render();
    gClickedRow = -1;
    CoopLobbyRml_Update(&view);
    CoopLobbyRml_Render();
    {
        Rml::Element* row = document->GetElementById("row-0");

        if (row == nullptr) {
            return Fail("row 0 missing after re-show");
        }
        const Rml::Vector2f offset = row->GetAbsoluteOffset(Rml::BoxArea::Border);
        const int x = (int) (offset.x + row->GetOffsetWidth() / 2.0f);
        const int y = (int) (offset.y + row->GetOffsetHeight() / 2.0f);

        CoopLobbyRml_MouseMove(x, y, true);
        CoopLobbyRml_MouseButton(true);
        CoopLobbyRml_MouseButton(false);
        CoopLobbyRml_Render();
    }
    if (gClickedRow != 0) {
        return Fail("mouse click after re-show did not call the row action");
    }
    CoopLobbyRml_Shutdown();
    CoopLobbyRml_Setup();
    CoopLobbyRml_SetAction(OnRow);
    CoopLobbyRml_Update(&view);
    CoopLobbyRml_Render();
    context = Rml::GetContext("coop-lobby");
    if ((context == nullptr) || (context->GetDocument(0) == nullptr)) {
        return Fail("re-setup did not create the document");
    }
    gClickedRow = -1;
    {
        Rml::Element* row = context->GetDocument(0)->GetElementById("row-3");

        if (row == nullptr) {
            return Fail("row 3 missing after re-setup");
        }
        const Rml::Vector2f offset = row->GetAbsoluteOffset(Rml::BoxArea::Border);
        const int x = (int) (offset.x + row->GetOffsetWidth() / 2.0f);
        const int y = (int) (offset.y + row->GetOffsetHeight() / 2.0f);

        CoopLobbyRml_MouseMove(x, y, true);
        CoopLobbyRml_MouseButton(true);
        CoopLobbyRml_MouseButton(false);
        CoopLobbyRml_Render();
    }
    if (gClickedRow != 3) {
        return Fail("mouse click after re-setup did not call the row action");
    }
    CoopLobbyRml_Shutdown();
    std::printf("coop_lobby_rml_test: PASS\n");
    return 0;
}
