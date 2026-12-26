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

// The 320 x 240 screen must hold every visible block: each child of #content stays inside #content's inner box,
// #content ends above #footer, and nothing in #footer leaves the screen.
static bool CheckLayout(Rml::ElementDocument* document, const char* what) {
    Rml::Element* content = document->GetElementById("content");
    Rml::Element* footer = document->GetElementById("footer");

    if ((content == nullptr) || (footer == nullptr)) {
        return Fail("layout: content or footer missing") == 0;
    }
    const float contentTop = content->GetAbsoluteOffset(Rml::BoxArea::Border).y;
    const float contentBottom = contentTop + content->GetOffsetHeight();
    const float footerTop = footer->GetAbsoluteOffset(Rml::BoxArea::Border).y;
    const float footerBottom = footerTop + footer->GetOffsetHeight();
    const float innerBottom = contentBottom - 2.0f; // 1 px border and 1 px padding

    if (footerBottom > 240.5f) {
        std::fprintf(stderr, "layout %s: footer bottom %.1f\n", what, footerBottom);
        return Fail("layout: the footer leaves the screen") == 0;
    }
    if (contentBottom > footerTop + 0.01f) {
        std::fprintf(stderr, "layout %s: content bottom %.1f, footer top %.1f\n", what, contentBottom, footerTop);
        return Fail("layout: the content box runs into the footer") == 0;
    }
    for (int i = 0; i < content->GetNumChildren(); i++) {
        Rml::Element* child = content->GetChild(i);

        if ((child == nullptr) || child->IsClassSet("hidden")) {
            continue;
        }
        const float top = child->GetAbsoluteOffset(Rml::BoxArea::Border).y;
        const float bottom = top + child->GetOffsetHeight();

        if ((top < contentTop - 0.01f) || (bottom > innerBottom + 0.01f)) {
            std::fprintf(stderr, "layout %s: content %.1f..%.1f (box bottom %.1f, footer top %.1f)\n", what, contentTop,
                         innerBottom, contentBottom, footerTop);
            for (int k = 0; k < content->GetNumChildren(); k++) {
                Rml::Element* c = content->GetChild(k);

                if (c == nullptr) {
                    continue;
                }
                const float t = c->GetAbsoluteOffset(Rml::BoxArea::Border).y;
                std::fprintf(stderr, "  child %d (%s): top %.1f height %.1f bottom %.1f%s\n", k, c->GetId().c_str(), t,
                             c->GetOffsetHeight(), t + c->GetOffsetHeight(), c->IsClassSet("hidden") ? " hidden" : "");
            }
            return Fail("layout: a content block runs past the content box") == 0;
        }
    }
    for (int i = 0; i < footer->GetNumChildren(); i++) {
        Rml::Element* child = footer->GetChild(i);

        if ((child == nullptr) || child->IsClassSet("hidden")) {
            continue;
        }
        const float bottom = child->GetAbsoluteOffset(Rml::BoxArea::Border).y + child->GetOffsetHeight();

        if (bottom > 240.5f) {
            std::fprintf(stderr, "layout %s: footer child %d (%s) bottom %.1f\n", what, i, child->GetId().c_str(),
                         bottom);
            return Fail("layout: a footer block leaves the screen") == 0;
        }
    }
    return true;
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
        // The Ship row before Ship color: a chosen game ship shows its own 52 x 36 picture beside the name on the
        // tall Ship row, and the color row below goes back to one text line; the Arwing model row stays plain text
        // and the color row keeps the painted Arwing.
        CoopLobbyView modelView = view;
        Rml::Element* content = document->GetElementById("content");
        Rml::Element* controls = document->GetElementById("controls");
        Rml::Element* row2 = document->GetElementById("row-2");
        Rml::Element* row3 = document->GetElementById("row-3");

        modelView.rowCount = 5;
        modelView.rows[2].kind = COOP_LOBBY_ROW_SHIP_MODEL;
        modelView.rows[2].enabled = true;
        modelView.shipModel = 1;
        std::snprintf(modelView.rows[2].label, sizeof(modelView.rows[2].label), "SHIP: WOLFEN");
        modelView.rows[3].kind = COOP_LOBBY_ROW_SHIP;
        modelView.rows[3].enabled = true;
        modelView.shipScheme = 2;
        std::snprintf(modelView.rows[3].label, sizeof(modelView.rows[3].label), "SHIP COLOR: GOLD");
        modelView.rows[4].kind = COOP_LOBBY_ROW_LEAVE;
        modelView.rows[4].enabled = true;
        std::snprintf(modelView.rows[4].label, sizeof(modelView.rows[4].label), "LEAVE THE SESSION");
        modelView.selected = 2;
        CoopLobbyRml_Update(&modelView);
        CoopLobbyRml_Render();
        if ((row2 == nullptr) || !row2->IsClassSet("ship-model") || row2->IsClassSet("ship") ||
            !row2->IsClassSet("preview") || !row2->IsClassSet("selected") || (row2->GetOffsetHeight() != 36)) {
            return Fail("the ship model row with a chosen ship is not the selected 36 pixel ship model row");
        }
        if (row2->GetInnerRML().find("SHIP: WOLFEN") == Rml::String::npos) {
            return Fail("the ship model row does not show the ship name");
        }
        {
            Rml::Element* preview = row2->GetFirstChild();
            int pixels = 0;
            int filled = 0;
            const Rml::Colourb previewBg = (preview != nullptr) ? preview->GetComputedValues().background_color() : Rml::Colourb();

            if ((preview == nullptr) || !preview->IsClassSet("ship-preview") || !preview->IsClassSet("ship-preview-m1")) {
                return Fail("the ship model row has no ship preview for the chosen model");
            }
            if ((preview->GetOffsetWidth() != 52) || (preview->GetOffsetHeight() != 36)) {
                return Fail("the ship model preview is not 52 by 36 pixels");
            }
            if (previewBg.alpha != 0) {
                return Fail("the ship model preview box paints a solid background under the pixels");
            }
            for (int line = 0; line < COOP_SHIP_MODEL_PREVIEW_H; line++) {
                Rml::Element* lineEl = preview->GetChild(line);

                if ((lineEl == nullptr) || !lineEl->IsClassSet("ship-line") ||
                    (lineEl->GetNumChildren() != COOP_SHIP_MODEL_PREVIEW_W)) {
                    return Fail("the ship model preview line does not have 13 pixels");
                }
                for (int col = 0; col < COOP_SHIP_MODEL_PREVIEW_W; col++) {
                    Rml::Element* px = lineEl->GetChild(col);
                    uint8_t rgb[3];
                    const bool shown = CoopShipModelPreview_Rgb(1, col, line, rgb);
                    const Rml::Colourb bg = (px != nullptr) ? px->GetComputedValues().background_color() : Rml::Colourb();

                    if ((px == nullptr) || !px->IsClassSet("ship-px")) {
                        return Fail("the ship model preview has a pixel that is not a ship pixel");
                    }
                    pixels++;
                    if (shown) {
                        filled++;
                        if ((bg.red != rgb[0]) || (bg.green != rgb[1]) || (bg.blue != rgb[2]) || (bg.alpha != 255)) {
                            return Fail("a ship model preview pixel does not have its model color");
                        }
                    } else if (bg.alpha != 0) {
                        return Fail("an empty ship model preview pixel is painted");
                    }
                }
            }
            if ((pixels != 117) || (filled < 12)) {
                return Fail("the ship model preview does not have 117 pixels and the ship's hull");
            }
        }
        {
            // Another chosen ship replaces the picture and its pixels: the cached markup is rebuilt when the model changes.
            CoopLobbyView swapView = modelView;
            Rml::Element* swapRow = document->GetElementById("row-2");
            Rml::Element* preview;
            int mismatches = 0;
            int swapFilled = 0;
            int changed = 0;

            swapView.shipModel = 4;
            std::snprintf(swapView.rows[2].label, sizeof(swapView.rows[2].label), "SHIP: VENOM FIGHTER 2");
            CoopLobbyRml_Update(&swapView);
            CoopLobbyRml_Render();
            preview = (swapRow != nullptr) ? swapRow->GetFirstChild() : nullptr;
            if ((preview == nullptr) || !preview->IsClassSet("ship-preview") || !preview->IsClassSet("ship-preview-m4") ||
                preview->IsClassSet("ship-preview-m1") ||
                (swapRow->GetInnerRML().find("SHIP: VENOM FIGHTER 2") == Rml::String::npos)) {
                return Fail("another chosen ship does not replace the ship model preview");
            }
            if ((preview->GetNumChildren() != COOP_SHIP_MODEL_PREVIEW_H) ||
                (preview->GetChild(0) == nullptr) ||
                (preview->GetChild(0)->GetNumChildren() != COOP_SHIP_MODEL_PREVIEW_W)) {
                return Fail("the replaced ship model preview does not have its 13 by 9 pixels");
            }
            for (int line = 0; line < COOP_SHIP_MODEL_PREVIEW_H; line++) {
                Rml::Element* lineEl = preview->GetChild(line);

                for (int col = 0; col < COOP_SHIP_MODEL_PREVIEW_W; col++) {
                    Rml::Element* px = (lineEl != nullptr) ? lineEl->GetChild(col) : nullptr;
                    uint8_t rgb[3];
                    uint8_t old[3];
                    const bool shown = CoopShipModelPreview_Rgb(4, col, line, rgb);
                    const bool was = CoopShipModelPreview_Rgb(1, col, line, old);
                    const Rml::Colourb bg = (px != nullptr) ? px->GetComputedValues().background_color() : Rml::Colourb();

                    if (px == nullptr) {
                        return Fail("the replaced ship model preview has a missing pixel");
                    }
                    if (shown) {
                        swapFilled++;
                        if ((bg.red != rgb[0]) || (bg.green != rgb[1]) || (bg.blue != rgb[2]) || (bg.alpha != 255)) {
                            mismatches++;
                        }
                    } else if (bg.alpha != 0) {
                        mismatches++;
                    }
                    if (shown && (!was || (old[0] != rgb[0]) || (old[1] != rgb[1]) || (old[2] != rgb[2]))) {
                        changed++;
                    }
                }
            }
            if ((swapFilled < 12) || (mismatches != 0) || (changed == 0)) {
                return Fail("the replaced ship model preview does not show the new ship's pixels");
            }
            CoopLobbyRml_Update(&modelView);
            CoopLobbyRml_Render();
        }
        if ((row3 == nullptr) || !row3->IsClassSet("ship") || !row3->IsClassSet("compact") || row3->IsClassSet("hidden")) {
            return Fail("the ship color row is not one compact line beside a chosen ship model");
        }
        if ((row3->GetFirstChild() != nullptr) && row3->GetFirstChild()->IsClassSet("ship-preview")) {
            return Fail("the ship color row still shows the Arwing preview beside a chosen ship model");
        }
        if ((controls == nullptr) || (controls->GetInnerRML().find("LEFT RIGHT CHANGE SHIP") == Rml::String::npos)) {
            return Fail("the ship model row does not show the Left/Right ship controls");
        }
        if (content != nullptr) {
            content->SetClass("pair", true);
        }
        CoopLobbyRml_Update(&modelView);
        CoopLobbyRml_Render();
        if ((content == nullptr) || content->IsClassSet("pair")) {
            return Fail("the lobby is still marked as a split-screen pair");
        }
        // The Arwing chosen: the model row is plain text again and the color row has the painted Arwing.
        modelView.shipModel = COOP_SHIP_MODEL_ARWING;
        std::snprintf(modelView.rows[2].label, sizeof(modelView.rows[2].label), "SHIP: ARWING");
        CoopLobbyRml_Update(&modelView);
        CoopLobbyRml_Render();
        if (!row2->IsClassSet("ship-model") || row2->IsClassSet("preview") || !HasText(row2, "SHIP: ARWING")) {
            return Fail("the Arwing ship model row is not plain text");
        }
        if (!row3->IsClassSet("ship") || row3->IsClassSet("compact") ||
            (row3->GetFirstChild() == nullptr) || !row3->GetFirstChild()->IsClassSet("ship-preview-2")) {
            return Fail("the Arwing ship color row has no tall color preview");
        }
        CoopLobbyRml_Update(&view);
        CoopLobbyRml_Render();
    }
    {
        // A split-screen pair: both local seats have a Ship model row (P1 and P2, both marked ship-model), the
        // content box carries the pair class and the second row gets the same Left/Right ship controls.
        CoopLobbyView pairView = view;
        Rml::Element* content = document->GetElementById("content");
        Rml::Element* controls = document->GetElementById("controls");
        Rml::Element* row2 = document->GetElementById("row-2");
        Rml::Element* row3 = document->GetElementById("row-3");

        pairView.rowCount = 5;
        pairView.shipPair = true;
        pairView.shipModel = COOP_SHIP_MODEL_ARWING;
        pairView.shipModel2 = 7;
        pairView.rows[2].kind = COOP_LOBBY_ROW_SHIP_MODEL;
        pairView.rows[2].enabled = true;
        std::snprintf(pairView.rows[2].label, sizeof(pairView.rows[2].label), "P1 SHIP: ARWING");
        pairView.rows[3].kind = COOP_LOBBY_ROW_SHIP_MODEL2;
        pairView.rows[3].enabled = true;
        std::snprintf(pairView.rows[3].label, sizeof(pairView.rows[3].label), "P2 SHIP: KATT'S SHIP");
        pairView.rows[4].kind = COOP_LOBBY_ROW_LEAVE;
        pairView.rows[4].enabled = true;
        std::snprintf(pairView.rows[4].label, sizeof(pairView.rows[4].label), "LEAVE THE SESSION");
        pairView.selected = 3;
        pairView.shipScheme = 2;
        CoopLobbyRml_Update(&pairView);
        CoopLobbyRml_Render();
        if ((content == nullptr) || !content->IsClassSet("pair")) {
            return Fail("a split-screen pair lobby is not marked with the pair class");
        }
        if (!row2->IsClassSet("ship-model") || (row2->GetInnerRML().find("ship-preview") != Rml::String::npos) ||
            !HasText(row2, "P1 SHIP: ARWING")) {
            return Fail("the P1 ship row is not a plain ship model row in a split-screen pair");
        }
        if (!row3->IsClassSet("ship-model") || !row3->IsClassSet("selected") ||
            (row3->GetInnerRML().find("ship-preview") != Rml::String::npos) ||
            !HasText(row3, "P2 SHIP: KATT'S SHIP")) {
            return Fail("the P2 ship row is not a selected plain ship model row with its name");
        }
        if ((controls == nullptr) || (controls->GetInnerRML().find("LEFT RIGHT CHANGE SHIP") == Rml::String::npos)) {
            return Fail("the P2 ship model row does not show the Left/Right ship controls");
        }
        {
            const Rml::Vector2f offset = row3->GetAbsoluteOffset(Rml::BoxArea::Border);
            const int x = (int) (offset.x + row3->GetOffsetWidth() / 2.0f);
            const int y = (int) (offset.y + row3->GetOffsetHeight() / 2.0f);

            gClickedRow = -1;
            CoopLobbyRml_MouseMove(x, y, true);
            CoopLobbyRml_MouseButton(true);
            CoopLobbyRml_MouseButton(false);
            CoopLobbyRml_Render();
            if (gClickedRow != 3) {
                return Fail("mouse click on the P2 ship row did not call the row action");
            }
        }
        CoopLobbyRml_Update(&view);
        CoopLobbyRml_Render();
        if (content->IsClassSet("pair")) {
            return Fail("the pair class stayed after a single-seat view");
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
            if ((preview->GetOffsetWidth() != 52) || (preview->GetOffsetHeight() != 36)) {
                return Fail("the ship preview is not 52 by 36 pixels");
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
    {
        // The starfield twinkles and the selected row pulses: their classes change over the frames the lobby shows.
        Rml::Element* star = document->GetElementById("star-1");
        Rml::Element* row0 = document->GetElementById("row-0");
        bool starFirst, starChanged = false;
        bool pulseFirst, pulseChanged = false;

        view.selected = 0;
        CoopLobbyRml_Update(&view);
        CoopLobbyRml_Render();
        if ((star == nullptr) || (row0 == nullptr)) {
            return Fail("a star or the selected row is missing");
        }
        starFirst = star->IsClassSet("tw-a") || star->IsClassSet("tw-b");
        pulseFirst = row0->IsClassSet("pulse");
        // The row pulse toggles every 16 frames (about 2 Hz at 60 frames a second), so look at up to 24 frames.
        for (int k = 0; (k < 24) && !(starChanged && pulseChanged); k++) {
            CoopLobbyRml_Update(&view);
            CoopLobbyRml_Render();
            if ((star->IsClassSet("tw-a") || star->IsClassSet("tw-b")) != starFirst) {
                starChanged = true;
            }
            if (row0->IsClassSet("pulse") != pulseFirst) {
                pulseChanged = true;
            }
        }
        if (!starChanged) {
            return Fail("the starfield does not twinkle");
        }
        if (!pulseChanged) {
            return Fail("the selected row does not pulse");
        }
    }
    {
        // Pictures, rules, event line, chat lines and the start countdown from the view.
        CoopLobbyView extra = view;
        Rml::Element* pic0;
        Rml::Element* rules;
        Rml::Element* logEl;
        Rml::Element* chatEl;
        Rml::Element* countdown;

        extra.hasPicture[0] = true;
        for (int py = 0; py < COOP_LOBBY_PIC; py++) {
            for (int px = 0; px < COOP_LOBBY_PIC; px++) {
                uint8_t* at = &extra.pictures[0][(py * COOP_LOBBY_PIC + px) * 3];

                at[0] = (uint8_t) (20 + px * 20);
                at[1] = (uint8_t) (30 + py * 20);
                at[2] = 200;
            }
        }
        std::snprintf(extra.rules[0], sizeof(extra.rules[0]), "RULES: CO-OP BALANCE - SHARED LIVES");
        std::snprintf(extra.rules[1], sizeof(extra.rules[1]), "MODE: ENDLESS SURVIVAL - LEVEL: AQUAS");
        extra.ruleLines = 2;
        std::snprintf(extra.log, sizeof(extra.log), "P2 JOINED AS FALCO");
        std::snprintf(extra.chat, sizeof(extra.chat), "CAPTAIN: NICE SHOT!");
        extra.countdown = 2;
        // Two passes: the banner takes its place under the rows laid out for this view, so the second pass has it.
        CoopLobbyRml_Update(&extra);
        CoopLobbyRml_Render();
        CoopLobbyRml_Update(&extra);
        CoopLobbyRml_Render();
        pic0 = document->GetElementById("pic-0");
        rules = document->GetElementById("rules");
        logEl = document->GetElementById("log");
        chatEl = document->GetElementById("chat");
        countdown = document->GetElementById("countdown");
        if ((pic0 == nullptr) || pic0->IsClassSet("hidden") || !pic0->IsClassSet("pic")) {
            return Fail("the player picture is not shown");
        }
        if ((pic0->GetNumChildren() != COOP_LOBBY_PIC) || (pic0->GetOffsetWidth() != 10) ||
            (pic0->GetOffsetHeight() != 10)) {
            return Fail("the player picture is not 10 lines of 10 pixels");
        }
        for (int row = 0; row < COOP_LOBBY_PIC; row++) {
            Rml::Element* lineEl = pic0->GetChild(row);

            if ((lineEl == nullptr) || !lineEl->IsClassSet("pic-line") || (lineEl->GetNumChildren() != COOP_LOBBY_PIC)) {
                return Fail("a player picture line does not have 10 pixels");
            }
            for (int col = 0; col < COOP_LOBBY_PIC; col++) {
                Rml::Element* px = lineEl->GetChild(col);
                const Rml::Colourb bg = (px != nullptr) ? px->GetComputedValues().background_color() : Rml::Colourb();
                const uint8_t* at = &extra.pictures[0][(row * COOP_LOBBY_PIC + col) * 3];

                if ((px == nullptr) || !px->IsClassSet("pic-px") || (bg.red != at[0]) || (bg.green != at[1]) ||
                    (bg.blue != at[2]) || (bg.alpha != 255)) {
                    return Fail("a player picture pixel does not carry its color");
                }
            }
        }
        if ((rules == nullptr) || rules->IsClassSet("hidden") ||
            (rules->GetInnerRML().find("RULES: CO-OP BALANCE - SHARED LIVES") == Rml::String::npos) ||
            (rules->GetInnerRML().find("MODE: ENDLESS SURVIVAL - LEVEL: AQUAS") == Rml::String::npos)) {
            return Fail("the rules panel does not show the rules and room line");
        }
        if (!HasText(logEl, "P2 JOINED AS FALCO") || logEl->IsClassSet("hidden")) {
            return Fail("the event line does not show a join");
        }
        if (!HasText(chatEl, "CAPTAIN: NICE SHOT!") || chatEl->IsClassSet("hidden")) {
            return Fail("the chat line is not shown in the footer");
        }
        if (!HasText(countdown, "STARTING IN 2...") || countdown->IsClassSet("hidden")) {
            return Fail("the start countdown is not shown");
        }
        {
            // The countdown banner sits below the rows, over the hint and message lines, and stays inside the content
            // box: it must not cover a row (no cut text) or run into the footer.
            Rml::Element* rows = document->GetElementById("rows");
            Rml::Element* content = document->GetElementById("content");

            if ((rows == nullptr) || (content == nullptr)) {
                return Fail("the rows or content block is missing");
            }
            const float rowsBottom = rows->GetAbsoluteOffset(Rml::BoxArea::Border).y + rows->GetOffsetHeight();
            const float bannerTop = countdown->GetAbsoluteOffset(Rml::BoxArea::Border).y;
            const float bannerBottom = bannerTop + countdown->GetOffsetHeight();
            const float contentBottom = content->GetAbsoluteOffset(Rml::BoxArea::Border).y + content->GetOffsetHeight();

            if ((bannerTop < rowsBottom - 0.01f) || (bannerTop > rowsBottom + 2.01f)) {
                return Fail("the countdown banner does not sit right under the rows");
            }
            if (bannerBottom > contentBottom - 1.01f) {
                return Fail("the countdown banner runs past the content box");
            }
        }
        extra.countdown = 0;
        extra.hasPicture[0] = false;
        extra.ruleLines = 0;
        extra.log[0] = '\0';
        extra.chat[0] = '\0';
        CoopLobbyRml_Update(&extra);
        CoopLobbyRml_Render();
        if (!pic0->IsClassSet("hidden")) {
            return Fail("the player picture stays without a picture");
        }
        if (!rules->IsClassSet("hidden") || !logEl->IsClassSet("hidden") || !chatEl->IsClassSet("hidden") ||
            !countdown->IsClassSet("hidden")) {
            return Fail("an empty rules panel, event line, chat line or countdown stays shown");
        }
        CoopLobbyRml_Update(&view);
        CoopLobbyRml_Render();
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
    {
        // Layout: the host's lobby with four players, rules, a hint, a message, every footer line and the oversized
        // ship row must fit the 320 x 240 screen.
        CoopLobbyView full;
        Rml::ElementDocument* lastDoc = document;

        context = Rml::GetContext("coop-lobby");
        if ((context == nullptr) || (context->GetDocument(0) == nullptr)) {
            return Fail("layout: no document after re-setup");
        }
        lastDoc = context->GetDocument(0);
        std::memset(&full, 0, sizeof(full));
        full.active = true;
        full.host = true;
        std::snprintf(full.title, sizeof(full.title), "CO-OP LOBBY");
        std::snprintf(full.status[0], sizeof(full.status[0]), "HOSTING ON PORT 61525, 4 OF 4 PLAYERS.");
        full.statusLines = 1;
        std::snprintf(full.players[0], sizeof(full.players[0]), "P1 YOU HOST: CAPTAIN - FOX - STANDARD READY");
        std::snprintf(full.players[1], sizeof(full.players[1]), "P2: SLIPPY - CRIMSON - NOT READY");
        std::snprintf(full.players[2], sizeof(full.players[2]), "P3: PEPPY - ROSE READY");
        std::snprintf(full.players[3], sizeof(full.players[3]), "P4: FALCO - GOLD READY");
        full.playerLines = 4;
        full.ships[0] = 0;
        full.ships[1] = 1;
        full.ships[2] = 3;
        full.ships[3] = 2;
        std::snprintf(full.rules[0], sizeof(full.rules[0]), "ORIGINAL - SHARED LIVES - FRIENDLY");
        std::snprintf(full.rules[1], sizeof(full.rules[1]), "OFF - READY OFF - MAX 4 - LATE JOIN");
        full.ruleLines = 2;
        full.rowCount = 6;
        full.rows[0].kind = COOP_LOBBY_ROW_START;
        full.rows[0].enabled = false;
        std::snprintf(full.rows[0].label, sizeof(full.rows[0].label), "START THE LEVEL");
        full.rows[1].kind = COOP_LOBBY_ROW_MODE;
        full.rows[1].enabled = true;
        std::snprintf(full.rows[1].label, sizeof(full.rows[1].label), "MODE: CAMPAIGN");
        full.rows[2].kind = COOP_LOBBY_ROW_LEVEL;
        full.rows[2].enabled = true;
        std::snprintf(full.rows[2].label, sizeof(full.rows[2].label), "START LEVEL: CORNERIA");
        full.rows[3].kind = COOP_LOBBY_ROW_SHIP_MODEL;
        full.rows[3].enabled = true;
        std::snprintf(full.rows[3].label, sizeof(full.rows[3].label), "SHIP: WOLFEN");
        full.rows[4].kind = COOP_LOBBY_ROW_SHIP;
        full.rows[4].enabled = true;
        std::snprintf(full.rows[4].label, sizeof(full.rows[4].label), "SHIP COLOR: GOLD");
        full.rows[5].kind = COOP_LOBBY_ROW_LEAVE;
        full.rows[5].enabled = true;
        std::snprintf(full.rows[5].label, sizeof(full.rows[5].label), "LEAVE THE SESSION");
        full.shipScheme = 2;
        full.shipModel = 1;
        full.selected = 4;
        std::snprintf(full.hint[0], sizeof(full.hint[0]), "WAITING FOR P2 TO GET READY.");
        full.hintLines = 1;
        std::snprintf(full.message[0], sizeof(full.message[0]), "PLAYER 4 JOINED.");
        full.messageLines = 1;
        std::snprintf(full.version, sizeof(full.version), "BUILD B807E085B7FE-DIRTY");
        std::snprintf(full.updateHint, sizeof(full.updateHint), "F1: UPDATES");
        std::snprintf(full.radio, sizeof(full.radio), "RADIO: SLIPPY [G / L3+UP]");
        std::snprintf(full.log, sizeof(full.log), "P2 CHANGED COLOR TO GOLD");
        std::snprintf(full.chat, sizeof(full.chat), "P3: GOOD LUCK!");
        CoopLobbyRml_Update(&full);
        CoopLobbyRml_Render();
        if (!CheckLayout(lastDoc, "host 4 players")) {
            return 1;
        }
    }
    {
        // Layout: the client's lobby with four players, three lines of rules and mode, six rows (the three picks on
        // one line), a two-line message and every footer line must fit too.
        CoopLobbyView full;
        Rml::ElementDocument* lastDoc = context->GetDocument(0);

        std::memset(&full, 0, sizeof(full));
        full.active = true;
        full.host = false;
        std::snprintf(full.title, sizeof(full.title), "CO-OP LOBBY");
        std::snprintf(full.status[0], sizeof(full.status[0]), "IN THE SESSION VIA RELAY ROOM");
        std::snprintf(full.status[1], sizeof(full.status[1]), "ABCD2345 4 OF 4 PLAYERS.");
        full.statusLines = 2;
        std::snprintf(full.players[0], sizeof(full.players[0]), "P1 HOST: CAPTAIN - FOX - STANDARD READY");
        std::snprintf(full.players[1], sizeof(full.players[1]), "P2 YOU: SLIPPY - CRIMSON READY");
        std::snprintf(full.players[2], sizeof(full.players[2]), "P3: PEPPY - ROSE READY");
        std::snprintf(full.players[3], sizeof(full.players[3]), "P4: FALCO - GOLD READY");
        full.playerLines = 4;
        full.ships[1] = 1;
        std::snprintf(full.rules[0], sizeof(full.rules[0]), "MODE: ENDLESS SURVIVAL - LEVEL: AQUAS");
        std::snprintf(full.rules[1], sizeof(full.rules[1]), "- CO-OP - SHARED LIVES 5 - FRIENDLY");
        std::snprintf(full.rules[2], sizeof(full.rules[2]), "HALF - READY ON - MAX 3");
        full.ruleLines = 3;
        full.rowCount = 7;
        for (int i = 0; i < 3; i++) {
            static const char* const names[3] = { "FALCO", "SLIPPY", "PEPPY" };

            full.rows[i].kind = COOP_LOBBY_ROW_CHOICE;
            full.rows[i].enabled = (i != 1);
            full.rows[i].current = (i == 1);
            std::snprintf(full.rows[i].label, sizeof(full.rows[i].label), "%s", names[i]);
        }
        full.rows[3].kind = COOP_LOBBY_ROW_SHIP_MODEL;
        full.rows[3].enabled = true;
        std::snprintf(full.rows[3].label, sizeof(full.rows[3].label), "SHIP: ARWING");
        full.rows[4].kind = COOP_LOBBY_ROW_SHIP;
        full.rows[4].enabled = true;
        std::snprintf(full.rows[4].label, sizeof(full.rows[4].label), "SHIP COLOR: CRIMSON");
        full.rows[5].kind = COOP_LOBBY_ROW_READY;
        full.rows[5].enabled = true;
        std::snprintf(full.rows[5].label, sizeof(full.rows[5].label), "CANCEL READY");
        full.rows[6].kind = COOP_LOBBY_ROW_LEAVE;
        full.rows[6].enabled = true;
        std::snprintf(full.rows[6].label, sizeof(full.rows[6].label), "LEAVE THE SESSION");
        full.shipScheme = 1;
        full.selected = 5;
        full.hintLines = 0; // the two-line message takes the hint's place, as CoopLobby_View does
        std::snprintf(full.message[0], sizeof(full.message[0]), "PLAYER 4 LEFT. STARTING THE LEVEL");
        std::snprintf(full.message[1], sizeof(full.message[1]), "AGAIN TOGETHER.");
        full.messageLines = 2;
        std::snprintf(full.version, sizeof(full.version), "BUILD B807E085B7FE-DIRTY");
        std::snprintf(full.updateHint, sizeof(full.updateHint), "F1: UPDATES");
        std::snprintf(full.radio, sizeof(full.radio), "RADIO: SAM [G / L3+UP]");
        std::snprintf(full.log, sizeof(full.log), "P4 LEFT");
        std::snprintf(full.chat, sizeof(full.chat), "P2: GOOD LUCK!");
        CoopLobbyRml_Update(&full);
        CoopLobbyRml_Render();
        if (!CheckLayout(lastDoc, "client 4 players")) {
            return 1;
        }
    }
    {
        // Layout: the split-screen pair's client lobby with four players, three lines of rules, eight rows (the
        // three picks on one line, P1 and P2 Ship, Ship color, Ready and Leave), a chosen ship model's tall picture,
        // a two-line message and every footer line must fit too in 320 x 240.
        CoopLobbyView full;
        Rml::ElementDocument* lastDoc = context->GetDocument(0);

        std::memset(&full, 0, sizeof(full));
        full.active = true;
        full.host = false;
        full.shipPair = true;
        std::snprintf(full.title, sizeof(full.title), "CO-OP LOBBY");
        std::snprintf(full.status[0], sizeof(full.status[0]), "IN THE SESSION VIA RELAY ROOM");
        std::snprintf(full.status[1], sizeof(full.status[1]), "ABCD2345 4 OF 4 PLAYERS.");
        full.statusLines = 2;
        std::snprintf(full.players[0], sizeof(full.players[0]), "P1 HOST: CAPTAIN - FOX - ARWING - STANDARD READY");
        std::snprintf(full.players[1], sizeof(full.players[1]), "P2 YOU: SLIPPY - KATT'S SHIP - CRIMSON READY");
        std::snprintf(full.players[2], sizeof(full.players[2]), "P3: PEPPY - UPW - ROSE READY");
        std::snprintf(full.players[3], sizeof(full.players[3]), "P4: FALCO - VF2 - GOLD READY");
        full.playerLines = 4;
        full.ships[1] = 1;
        std::snprintf(full.rules[0], sizeof(full.rules[0]), "MODE: ENDLESS SURVIVAL - LEVEL: AQUAS");
        std::snprintf(full.rules[1], sizeof(full.rules[1]), "- CO-OP - SHARED LIVES 5 - FRIENDLY");
        std::snprintf(full.rules[2], sizeof(full.rules[2]), "HALF - READY ON - MAX 3");
        full.ruleLines = 3;
        full.rowCount = 8;
        for (int i = 0; i < 3; i++) {
            static const char* const names[3] = { "FALCO", "SLIPPY", "PEPPY" };

            full.rows[i].kind = COOP_LOBBY_ROW_CHOICE;
            full.rows[i].enabled = (i != 1);
            full.rows[i].current = (i == 1);
            std::snprintf(full.rows[i].label, sizeof(full.rows[i].label), "%s", names[i]);
        }
        full.rows[3].kind = COOP_LOBBY_ROW_SHIP_MODEL;
        full.rows[3].enabled = true;
        std::snprintf(full.rows[3].label, sizeof(full.rows[3].label), "P1 SHIP: UPGRADED WOLFEN");
        full.rows[4].kind = COOP_LOBBY_ROW_SHIP_MODEL2;
        full.rows[4].enabled = true;
        std::snprintf(full.rows[4].label, sizeof(full.rows[4].label), "P2 SHIP: VENOM FIGHTER 1");
        full.rows[5].kind = COOP_LOBBY_ROW_SHIP;
        full.rows[5].enabled = true;
        std::snprintf(full.rows[5].label, sizeof(full.rows[5].label), "SHIP COLOR: CRIMSON");
        full.rows[6].kind = COOP_LOBBY_ROW_READY;
        full.rows[6].enabled = true;
        std::snprintf(full.rows[6].label, sizeof(full.rows[6].label), "CANCEL READY");
        full.rows[7].kind = COOP_LOBBY_ROW_LEAVE;
        full.rows[7].enabled = true;
        std::snprintf(full.rows[7].label, sizeof(full.rows[7].label), "LEAVE THE SESSION");
        full.shipScheme = 1;
        full.shipModel = 2;
        full.shipModel2 = 3;
        full.hasPicture[0] = true;
        for (int i = 0; i < COOP_LOBBY_PIC * COOP_LOBBY_PIC * 3; i++) {
            full.pictures[0][i] = (uint8_t) (40 + (i % 200));
        }
        full.selected = 5;
        full.hintLines = 0;
        std::snprintf(full.message[0], sizeof(full.message[0]), "PLAYER 4 LEFT. STARTING THE LEVEL");
        std::snprintf(full.message[1], sizeof(full.message[1]), "AGAIN TOGETHER.");
        full.messageLines = 2;
        std::snprintf(full.version, sizeof(full.version), "BUILD B807E085B7FE-DIRTY");
        std::snprintf(full.updateHint, sizeof(full.updateHint), "F1: UPDATES");
        std::snprintf(full.radio, sizeof(full.radio), "RADIO: SAM [G / L3+UP]");
        std::snprintf(full.log, sizeof(full.log), "P4 LEFT");
        std::snprintf(full.chat, sizeof(full.chat), "P2: GOOD LUCK!");
        CoopLobbyRml_Update(&full);
        CoopLobbyRml_Render();
        {
            Rml::Element* player0 = lastDoc->GetElementById("player-0");
            Rml::Element* pic0 = lastDoc->GetElementById("pic-0");

            if ((player0 == nullptr) || (pic0 == nullptr) || pic0->IsClassSet("hidden")) {
                return Fail("the split pair lobby does not show the player picture");
            }
            const float picTop = pic0->GetAbsoluteOffset(Rml::BoxArea::Border).y;
            const float playerTop = player0->GetAbsoluteOffset(Rml::BoxArea::Border).y;

            if ((pic0->GetOffsetHeight() != COOP_LOBBY_PIC) || (picTop < playerTop - 0.01f) ||
                (picTop + pic0->GetOffsetHeight() > playerTop + player0->GetOffsetHeight() + 0.01f)) {
                return Fail("the split pair lobby clips the player picture");
            }
        }
        if (!CheckLayout(lastDoc, "client split pair 4 players")) {
            return 1;
        }
    }
    CoopLobbyRml_Shutdown();
    std::printf("coop_lobby_rml_test: PASS\n");
    return 0;
}
