// src/tamagotchi/ParkScene.h
#pragma once
#include "../render/Scene.h"
#include "../render/RenderObject.h"
#include "../render/Sprite.h"
#include "../render/TextUtil.h"
#include "../render/Blend.h"
#include "../assets/AssetManager.h"
#include "../ColorTuner.h"
#include "Pet.h"
#include "OrphanageManager.h"
#include <vector>
#include <memory>
#include <functional>
#include <math.h>
#include <SD_MMC.h>
#include <ArduinoJson.h>

class ParkScene : public Scene {
public:
    using SelectPetCallback = std::function<void(const String& petId)>;
    using RenamePetCallback = std::function<void(const String& petId, const String& currentName)>;
    using BackCallback      = std::function<void()>;

    struct PlazaActor {
        String id;
        String name;
        String species;
        PetStage stage = PetStage::Baby;
        uint32_t dnaSeed = 0;
        String personality = "Normal";
        String brainType = "STD";
        float hunger = 100.0f;
        float trust = 5.0f;

        float x = 60.0f;
        float y = 110.0f;
        float targetX = 60.0f;
        float targetY = 110.0f;
        float waitTimer = 0.0f;
        float walkSpeed = 12.0f;
        bool isMoving = false;
        bool flipX = false;
        bool arrivedInFormation = false;

        float animTimer = 0.0f;
        float stepInterval = 0.35f;
        uint8_t currentFrame = 0;
        uint8_t idleFrames = 1;
        uint8_t walkFrames = 1;

        std::shared_ptr<Texture> idleTex = nullptr;
        std::shared_ptr<Texture> walkTex = nullptr;
    };

    ParkScene(SelectPetCallback onSelect, RenamePetCallback onRename, BackCallback onBack)
        : onSelectPet(onSelect), onRenamePet(onRename), onBackToMain(onBack) {}

    void enter() override {
        formationMode = false;
        selectedIndex = -1;
        activePetId = Pet::getActivePetId();

        if (!bgPlazaTex) {
            bgPlazaTex = AssetManager::getInstance().getTexture("/tama/ui/Plaza/bg_plaza.png");
        }
        if (!iconsPlazaTex) {
            iconsPlazaTex = AssetManager::getInstance().getTexture("/tama/ui/Plaza/icons_plaza.png");
        }

        camX = targetCamX = 74.0f;
        loadActorsFromSD();

        plazaRenderer = std::make_shared<PlazaRenderObject>(*this);
        addObject(plazaRenderer);
        Serial.printf("[PLAZA] Abriendo Plaza Mii con %d Tamas conviviendo.\n", (int)actors.size());
    }

    void exit() override {
        clearObjects();
        actors.clear();
        bgPlazaTex = nullptr;
        iconsPlazaTex = nullptr;
        plazaRenderer = nullptr;
        for (int i = 0; i < 3; ++i) orphanTextures[i] = nullptr;
        AssetManager::getInstance().clearUnused();
    }

    void loadActorsFromSD() {
        actors.clear();
        auto ids = Pet::listSavedPetIds();

        for (size_t i = 0; i < ids.size() && i < 6; ++i) {
            String path = "/config/pets/" + ids[i] + ".json";
            File f = SD_MMC.open(path, "r");
            if (!f) continue;

            StaticJsonDocument<256> filter;
            filter["id"]         = true;
            filter["name"]       = true;
            filter["species"]    = true;
            filter["stage"]      = true;
            filter["dna"]        = true;
            filter["g_tag"]      = true;
            filter["brain_type"] = true;
            filter["hunger"]     = true;
            filter["trust"]      = true;

            DynamicJsonDocument doc(2048);
            DeserializationError err = deserializeJson(doc, f, DeserializationOption::Filter(filter));
            f.close();
            if (err) continue;

            PlazaActor act;
            act.id          = ids[i];
            act.species     = doc["species"]    | "tiernito";
            String defPlazaName = "Tama #" + String((int)(i + 1));
            act.name        = doc["name"]       | defPlazaName.c_str();
            act.stage       = static_cast<PetStage>(doc["stage"] | 1);
            act.dnaSeed     = doc["dna"].as<uint32_t>();
            act.personality = doc["g_tag"]      | "Incubando...";
            act.brainType   = doc["brain_type"] | "STD";
            act.hunger      = doc["hunger"]     | 100.0f;
            act.trust       = doc["trust"]      | 5.0f;

            act.x = (float)random(16, 250);
            act.y = (float)random(54, 190);
            act.targetX = (float)random(16, 250);
            act.targetY = (float)random(54, 190);
            act.waitTimer = (float)random(10, 40) / 10.0f;
            act.walkSpeed = 10.0f + (float)random(0, 6);
            act.stepInterval = 0.30f + (float)random(0, 15) / 100.0f;
            act.arrivedInFormation = false;

            AssetManager::getInstance().setActiveDnaSeed(act.dnaSeed);
            String idlePath = Pet::resolveSpritePathFor(act.species, act.stage, "idle");
            String walkPath = Pet::resolveSpritePathFor(act.species, act.stage, "walk");

            act.idleTex = AssetManager::getInstance().getTexture(idlePath.c_str());
            act.walkTex = AssetManager::getInstance().getTexture(walkPath.c_str());
            if (!act.walkTex && act.idleTex) act.walkTex = act.idleTex;

            if (act.idleTex) act.idleFrames = max(1, act.idleTex->width / 48);
            act.walkFrames = act.walkTex ? max(1, act.walkTex->width / 48) : act.idleFrames;

            actors.push_back(act);
        }
    }

    void getFormationSlot(size_t index, int16_t& outX, int16_t& outY) const {
        int col = index % 3;
        int row = index / 3;
        outX = 82 + (col * 54);
        outY = 72 + (row * 90);
    }

    void toggleWhistleFormation() {
        formationMode = !formationMode;
        if (formationMode) {
            targetCamX = 74.0f;
            Serial.println("[PLAZA] ¡PRIIII! Silbato activado: alineando Tamas en formación.");
            for (size_t i = 0; i < actors.size(); ++i) {
                int16_t sx, sy;
                getFormationSlot(i, sx, sy);
                actors[i].targetX = (float)sx;
                actors[i].targetY = (float)sy;
                actors[i].isMoving = true;
                actors[i].arrivedInFormation = false;
            }
        } else {
            Serial.println("[PLAZA] Rompan filas: caminata libre.");
            for (size_t i = 0; i < actors.size(); ++i) {
                actors[i].targetX = (float)random(16, 256);
                actors[i].targetY = (float)random(54, 200);
                actors[i].waitTimer = (float)random(10, 35) / 10.0f;
                actors[i].arrivedInFormation = false;
            }
        }
    }

    void update(float dt) override {
        camX += (targetCamX - camX) * (1.0f - expf(-14.0f * dt));
        camX = constrain(camX, 0.0f, 148.0f);

        for (size_t i = 0; i < actors.size(); ++i) {
            auto& a = actors[i];
            float dx = a.targetX - a.x;
            float dy = a.targetY - a.y;
            float dist = sqrtf(dx * dx + dy * dy);

            if (formationMode) {
                if (!a.arrivedInFormation && dist > 1.5f) {
                    a.isMoving = true;
                    float runSpeed = 40.0f;
                    a.x += (dx / dist) * runSpeed * dt;
                    a.y += (dy / dist) * runSpeed * dt;
                    a.flipX = (dx > 0.5f);
                } else {
                    a.x = a.targetX;
                    a.y = a.targetY;
                    a.isMoving = false;
                    a.flipX = false;
                    a.arrivedInFormation = true;
                }
            } else {
                a.arrivedInFormation = false;
                if (a.waitTimer > 0.0f) {
                    a.waitTimer -= dt;
                    a.isMoving = false;
                } else if (dist > 2.0f) {
                    a.isMoving = true;
                    float speed = (a.stage == PetStage::Egg) ? 0.0f : a.walkSpeed;
                    if (speed > 0.0f) {
                        a.x += (dx / dist) * speed * dt;
                        a.y += (dy / dist) * speed * dt;
                        a.flipX = (dx > 0.5f);
                    } else {
                        a.isMoving = false;
                        a.waitTimer = 4.0f;
                    }
                } else {
                    a.isMoving = false;
                    a.flipX = false;
                    a.waitTimer = 2.0f + (float)random(0, 40) / 10.0f;
                    a.targetX = (float)random(16, 256);
                    a.targetY = (float)random(54, 200);
                }
            }

            float frameInterval = a.isMoving ? a.stepInterval : 0.40f;
            a.animTimer += dt;
            if (a.animTimer >= frameInterval) {
                a.animTimer = 0.0f;
                uint8_t maxF = a.isMoving ? a.walkFrames : a.idleFrames;
                a.currentFrame = (a.currentFrame + 1) % max(1, (int)maxF);
            }
        }

        if (showOrphanageModal) {
            if (isBannerFading) {
                orphanBannerAlpha -= (dt * 650.0f);
                if (orphanBannerAlpha <= 0.0f) {
                    orphanBannerAlpha = 0.0f;
                    showOrphanBanner = false;
                    isBannerFading = false;
                }
            }

            if (!isDraggingCarousel) {
                float nearest = roundf(targetCarouselIndex);
                nearest = constrain(nearest, 0.0f, 2.0f);
                targetCarouselIndex += (nearest - targetCarouselIndex) * (1.0f - expf(-14.0f * dt));
            }
            carouselIndex += (targetCarouselIndex - carouselIndex) * (1.0f - expf(-18.0f * dt));
            carouselIndex = constrain(carouselIndex, -0.2f, 2.2f);

            orphanAnimTimer += dt;
            if (orphanAnimTimer >= 0.25f) {
                orphanAnimTimer = 0.0f;
                orphanCurrentFrame = (orphanCurrentFrame + 1) % 4;
            }
        }
    }

    void onTouch(uint16_t tx, uint16_t ty) override {
        if (millis() - lastTouchTime < 220) return;
        lastTouchTime = millis();

        // 0. Interacción con el Orfanato (Banner + Carrusel)
        if (showOrphanageModal) {
            if (tx >= 130 && tx <= 168 && ty >= 48 && ty <= 80) {
                showOrphanageModal = false;
                showOrphanBanner = false;
                showOrphanDetailCard = false;
                return;
            }

            if (!OrphanageManager::getInstance().isReady()) {
                if (ty >= 180 && ty <= 225 && tx >= 20 && tx <= 152) {
                    showOrphanageModal = false;
                }
                return;
            }

            if (showOrphanBanner && !isBannerFading) {
                isBannerFading = true;
                Serial.println("[ORFANATO] Banner tocado: desvaneciendo y mostrando carrusel...");
                return;
            }

            if (showOrphanDetailCard) {
                int curIdx = (int)roundf(constrain(carouselIndex, 0.0f, 2.0f));
                if (ty >= 214 && ty <= 252 && tx >= 20 && tx <= 152) {
                    if (actors.size() < 6) {
                        String newId;
                        if (OrphanageManager::getInstance().adoptCandidate(curIdx, newId)) {
                            showOrphanageModal = false;
                            showOrphanDetailCard = false;
                            loadActorsFromSD();
                            Serial.printf("[ORFANATO] ¡Adoptado con exito! ID: %s\n", newId.c_str());
                        }
                    }
                    return;
                }
                showOrphanDetailCard = false;
                return;
            }

            if (ty >= 120 && ty <= 180) {
                if (tx <= 32) { targetCarouselIndex = max(0.0f, targetCarouselIndex - 1.0f); return; }
                if (tx >= 140) { targetCarouselIndex = min(2.0f, targetCarouselIndex + 1.0f); return; }
            }

            if (tx >= 45 && tx <= 127 && ty >= 95 && ty <= 185) {
                showOrphanDetailCard = true;
                return;
            }

            if (!isDraggingCarousel) {
                isDraggingCarousel = true;
                lastCarouselTouchX = tx;
            } else {
                int16_t dx = tx - lastCarouselTouchX;
                lastCarouselTouchX = tx;
                targetCarouselIndex -= ((float)dx / 65.0f);
                targetCarouselIndex = constrain(targetCarouselIndex, -0.2f, 2.2f);
            }
            return;
        }

        // 1. Ficha de inspección de un Tama existente en la Plaza
        if (selectedIndex >= 0 && selectedIndex < (int)actors.size()) {
            if (tx >= 134 && tx <= 164 && ty >= 56 && ty <= 86) {
                selectedIndex = -1;
                return;
            }
            if (tx >= 20 && tx <= 152 && ty >= 176 && ty <= 208) {
                String chosenId = actors[selectedIndex].id;
                selectedIndex = -1;
                if (onSelectPet) onSelectPet(chosenId);
                return;
            }
            if (tx >= 20 && tx <= 152 && ty >= 214 && ty <= 246) {
                String chosenId = actors[selectedIndex].id;
                String curName  = actors[selectedIndex].name;
                selectedIndex = -1;
                if (onRenamePet) onRenamePet(chosenId, curName);
                return;
            }
            return;
        }

        // 2. Iconos superiores minimalistas
        if (tx <= 40 && ty <= 40) {
            if (onBackToMain) onBackToMain();
            return;
        }
        if (tx >= 128 && ty <= 42) {
            toggleWhistleFormation();
            return;
        }

        // 3. Botón Orfanato (+) en la esquina inferior derecha
        if (ty >= 270 && tx >= 120) {
            showOrphanageModal = true;
            showOrphanBanner = true;
            orphanBannerAlpha = 255.0f;
            isBannerFading = false;
            carouselIndex = targetCarouselIndex = 0.0f;
            showOrphanDetailCard = false;

            const auto& list = OrphanageManager::getInstance().getCandidates();
            for (size_t i = 0; i < 3; ++i) {
                if (i < list.size()) {
                    AssetManager::getInstance().setActiveDnaSeed(list[i].dnaSeed);
                    String p = Pet::resolveSpritePathFor(list[i].species, list[i].stage, "idle");
                    orphanTextures[i] = AssetManager::getInstance().getTexture(p.c_str());
                    orphanFrames[i] = orphanTextures[i] ? max(1, orphanTextures[i]->width / 48) : 1;
                } else {
                    orphanTextures[i] = nullptr;
                }
            }
            return;
        }

        // 4. Toque sobre un Tama en la Plaza
        for (int i = (int)actors.size() - 1; i >= 0; --i) {
            int16_t screenX = (int16_t)(actors[i].x - camX);
            int16_t screenY = (int16_t)actors[i].y;
            if (tx >= screenX && tx <= screenX + 48 && ty >= screenY && ty <= screenY + 48) {
                selectedIndex = i;
                return;
            }
        }

        // 5. Panning de cámara lateral con toque
        if (tx < 50) {
            targetCamX = max(0.0f, targetCamX - 45.0f);
        } else if (tx > 122) {
            targetCamX = min(148.0f, targetCamX + 45.0f);
        }
    }

    void onTouchReleased() override {
        isDraggingCam = false;
        isDraggingCarousel = false;
    }

private:
    SelectPetCallback onSelectPet = nullptr;
    RenamePetCallback onRenamePet = nullptr;
    BackCallback onBackToMain = nullptr;

    std::vector<PlazaActor> actors;
    String activePetId = "pet_001";
    bool formationMode = false;
    int selectedIndex = -1;

    // Estados del Orfanato
    bool showOrphanageModal = false;
    bool showOrphanBanner = true;
    float orphanBannerAlpha = 255.0f;
    bool isBannerFading = false;

    float carouselIndex = 0.0f;
    float targetCarouselIndex = 0.0f;
    bool isDraggingCarousel = false;
    int16_t lastCarouselTouchX = 0;
    bool showOrphanDetailCard = false;

    float orphanAnimTimer = 0.0f;
    uint8_t orphanCurrentFrame = 0;
    std::shared_ptr<Texture> orphanTextures[3] = { nullptr, nullptr, nullptr };
    uint8_t orphanFrames[3] = { 1, 1, 1 };

    uint32_t lastTouchTime = 0;
    float camX = 74.0f;
    float targetCamX = 74.0f;
    bool isDraggingCam = false;

    std::shared_ptr<Texture> bgPlazaTex = nullptr;
    std::shared_ptr<Texture> iconsPlazaTex = nullptr;

    class PlazaRenderObject : public RenderObject {
    public:
        PlazaRenderObject(ParkScene& p) : parent(p) {
            layer = RenderLayer::UI;
        }

        Size2 getSize() const override { return {172, 320}; }

        void draw(RenderContext& ctx) override {
            drawPlazaBackground(ctx);

            for (size_t i = 0; i < parent.actors.size(); ++i) {
                drawActor(ctx, parent.actors[i]);
            }

            drawMinimalistControls(ctx);

            if (parent.selectedIndex >= 0 && parent.selectedIndex < (int)parent.actors.size()) {
                drawInspectModal(ctx, parent.actors[parent.selectedIndex]);
            }

            if (parent.showOrphanageModal) {
                drawOrphanageModal(ctx);
            }
        }

    private:
        ParkScene& parent;

        void drawPlazaBackground(RenderContext& ctx) {
            if (parent.bgPlazaTex && parent.bgPlazaTex->pixels) {
                int16_t texW = parent.bgPlazaTex->width;
                int16_t texH = parent.bgPlazaTex->height;
                int16_t startSrcX = (int16_t)parent.camX;

                for (int16_t y = 0; y < ctx.height; ++y) {
                    int16_t srcY = (y * texH) / ctx.height;
                    if (srcY >= texH) srcY = texH - 1;
                    uint16_t* srcRow = &parent.bgPlazaTex->pixels[srcY * texW];
                    uint16_t* dstRow = &ctx.framebuffer[y * ctx.width];

                    for (int16_t x = 0; x < ctx.width; ++x) {
                        int16_t srcX = startSrcX + x;
                        if (srcX >= texW) srcX = texW - 1;
                        dstRow[x] = srcRow[srcX];
                    }
                }
            } else {
                drawMiiPlazaFloor(ctx);
            }
        }

        void drawMiiPlazaFloor(RenderContext& ctx) {
            static const uint16_t tileColors[4] = { 0xEF7D, 0xE79C, 0xDF7E, 0xF79B };
            uint16_t cGrout = colorTunerCorrect565(DOMAIN_PLAZA, 0xD6BA);
            uint16_t cTiles[4];
            for (int i = 0; i < 4; ++i) cTiles[i] = colorTunerCorrect565(DOMAIN_PLAZA, tileColors[i]);

            for (int16_t y = 34; y < 274; ++y) {
                int16_t yShift = (y >> 3);
                uint16_t* rowPtr = &ctx.framebuffer[y * ctx.width];
                for (int16_t x = 0; x < ctx.width; ++x) {
                    int16_t u = x + yShift;
                    int16_t v = y - (x >> 3);
                    int16_t modU = ((u % 22) + 22) % 22;
                    int16_t modV = ((v % 22) + 22) % 22;

                    uint16_t c = cGrout;
                    if (modU >= 2 && modV >= 2) {
                        c = cTiles[((u / 22) + (v / 22)) & 3];
                    }
                    rowPtr[x] = c;
                }
            }
        }

        void drawMinimalistControls(RenderContext& ctx) {
            drawWiiRoundButton(ctx, 8, 8, 24, 0x4903, 0xFFFF, "<");

            uint16_t whistleCol = parent.formationMode ? 0x54A8 : 0x4903;
            drawWiiWhistleIcon(ctx, ctx.width - 32, 8, whistleCol);

            drawWiiRoundButton(ctx, ctx.width - 34, ctx.height - 36, 26, 0x54A8, 0xFFFF, "+");
        }

        void drawWiiRoundButton(RenderContext& ctx, int16_t bx, int16_t by, int16_t size, uint16_t bgCol, uint16_t fgCol, const char* label) {
            uint16_t cBorder = colorTunerCorrect565(DOMAIN_HUD, 0x2104);
            int16_t r = size / 2;
            int16_t cx = bx + r;
            int16_t cy = by + r;

            for (int16_t y = -r; y <= r; ++y) {
                int16_t py = cy + y;
                if (py < 0 || py >= ctx.height) continue;
                for (int16_t x = -r; x <= r; ++x) {
                    int16_t px = cx + x;
                    if (px < 0 || px >= ctx.width) continue;
                    int d2 = x * x + y * y;
                    if (d2 <= r * r) {
                        uint16_t c = (d2 >= (r - 1) * (r - 1)) ? cBorder : bgCol;
                        ctx.framebuffer[py * ctx.width + px] = c;
                    }
                }
            }
            TextUtil::drawWrappedText(ctx, cx - 3, cy - 4, label, fgCol, 12, 10);
        }

        void drawWiiWhistleIcon(RenderContext& ctx, int16_t bx, int16_t by, uint16_t fillCol) {
            uint16_t cBorder = 0x2104;
            for (int16_t y = 0; y < 24; ++y) {
                for (int16_t x = 0; x < 24; ++x) {
                    bool isBody = ((x >= 8 && x <= 20 && y >= 8 && y <= 20) || (x >= 2 && x <= 10 && y >= 11 && y <= 16));
                    bool isBorder = isBody && (x == 2 || x == 20 || y == 8 || y == 20 || y == 11 || y == 16);
                    if (isBody) ctx.drawPixel(bx + x, by + y, isBorder ? cBorder : fillCol);
                }
            }
            ctx.drawPixel(bx + 12, by + 13, 0xFFFF);
            ctx.drawPixel(bx + 13, by + 13, 0xFFFF);
        }

        void drawActor(RenderContext& ctx, const PlazaActor& a) {
            std::shared_ptr<Texture> tex = a.isMoving ? a.walkTex : a.idleTex;
            if (!tex) tex = a.idleTex;
            if (!tex || !tex->pixels) return;

            int16_t ax = (int16_t)(a.x - parent.camX);
            int16_t bounceY = (a.isMoving && !parent.formationMode && (a.currentFrame % 2 == 1)) ? -2 : 0;
            int16_t ay = (int16_t)a.y + bounceY;

            if (ax < -48 || ax >= ctx.width) return;

            uint16_t shadowCol = colorTunerCorrect565(DOMAIN_WORLD, 0x94B2);
            int16_t feetY = (int16_t)a.y + 44;
            for (int16_t sy = -2; sy <= 2; ++sy) {
                int16_t py = feetY + sy;
                if (py < 34 || py >= 274) continue;
                for (int16_t sx = -10; sx <= 10; ++sx) {
                    if ((sx * sx) + (sy * sy * 25) <= 100) {
                        ctx.drawPixel(ax + 24 + sx, py, shadowCol);
                    }
                }
            }

            int16_t srcOffsetX = a.currentFrame * 48;
            for (int16_t dy = 0; dy < 48; ++dy) {
                int16_t py = ay + dy;
                if (py < 34 || py >= 274) continue;
                for (int16_t dx = 0; dx < 48; ++dx) {
                    int16_t px = ax + dx;
                    if (px < 0 || px >= ctx.width) continue;

                    int16_t srcX = srcOffsetX + (a.flipX ? (47 - dx) : dx);
                    if (srcX >= tex->width || dy >= tex->height) continue;

                    uint32_t idx = dy * tex->width + srcX;
                    uint8_t alpha = tex->alpha ? tex->alpha[idx] : 255;
                    if (alpha == 0) continue;

                    uint16_t col = tex->pixels[idx];
                    if (alpha == 255) {
                        ctx.framebuffer[py * ctx.width + px] = col;
                    } else {
                        ctx.framebuffer[py * ctx.width + px] = blendRGB565(ctx.framebuffer[py * ctx.width + px], col, alpha);
                    }
                }
            }

            bool isActive = (a.id == parent.activePetId);
            String label = a.name.substring(0, 8);
            int16_t tw = label.length() * 6;
            int16_t tx = ax + (48 - tw) / 2;
            int16_t ty = (int16_t)a.y + 48;

            if (ty + 9 < 274) {
                uint16_t tagBg = isActive ? colorTunerCorrect565(DOMAIN_POPUP_DAY, 0xCE40)
                                          : colorTunerCorrect565(DOMAIN_POPUP_DAY, 0x4903);
                for (int16_t by = -1; by <= 8; ++by) {
                    for (int16_t bx = -2; bx <= tw + 1; ++bx) {
                        ctx.drawPixel(tx + bx, ty + by, tagBg);
                    }
                }
                TextUtil::drawWrappedText(ctx, tx, ty, label.c_str(), 0xFFFF, tw + 6, 10);
            }
        }

        void drawInspectModal(RenderContext& ctx, const PlazaActor& a) {
            int16_t mx = 10, my = 54, mw = 152, mh = 202;
            uint16_t cBorder = colorTunerCorrect565(DOMAIN_POPUP_DAY, 0x4903);
            uint16_t cBody   = colorTunerCorrect565(DOMAIN_POPUP_DAY, 0xF6FA);
            uint16_t cAccent = colorTunerCorrect565(DOMAIN_POPUP_DAY, 0x9000);

            for (int16_t y = 0; y < mh; ++y) {
                for (int16_t x = 0; x < mw; ++x) {
                    uint16_t col = (x < 2 || x >= mw - 2 || y < 2 || y >= mh - 2) ? cBorder : cBody;
                    ctx.drawPixel(mx + x, my + y, col);
                }
            }

            drawPillButton(ctx, mx + mw - 24, my + 6, 18, 18, 0xF800, 0xFFFF, "X");
            TextUtil::drawWrappedText(ctx, mx + 10, my + 10, a.name.c_str(), cAccent, mw - 38, 12);

            String info = "Raza: " + a.species +
                          "\nEtapa: " + stageToString(a.stage) +
                          "\nADN: " + a.personality +
                          "\nMente: " + a.brainType +
                          "\nHambre: " + String((int)a.hunger) + "%" +
                          "\nApego: " + String((int)a.trust) + "%";
            TextUtil::drawWrappedText(ctx, mx + 10, my + 28, info.c_str(), cBorder, mw - 20, 90);

            bool isAlreadyActive = (a.id == parent.activePetId);
            drawPillButton(ctx, mx + 10, my + 122, mw - 20, 30,
                           isAlreadyActive ? 0x31A6 : 0x54A8, 0xFFFF,
                           isAlreadyActive ? "SEGUIR PASEANDO" : "LLEVAR DE PASEO");

            drawPillButton(ctx, mx + 10, my + 160, mw - 20, 30, 0xCE40, 0xFFFF, "CAMBIAR NOMBRE");
        }

        void drawOrphanageModal(RenderContext& ctx) {
            int16_t mx = 10, my = 50, mw = 152, mh = 214;
            uint16_t cBorder = colorTunerCorrect565(DOMAIN_POPUP_DAY, 0x4903);
            uint16_t cBody   = colorTunerCorrect565(DOMAIN_POPUP_DAY, 0xF6FA);
            uint16_t cAccent = colorTunerCorrect565(DOMAIN_POPUP_DAY, 0x9000);
            uint16_t cGold   = colorTunerCorrect565(DOMAIN_POPUP_DAY, 0xCE40);

            for (int16_t y = 0; y < mh; ++y) {
                for (int16_t x = 0; x < mw; ++x) {
                    uint16_t col = (x < 2 || x >= mw - 2 || y < 2 || y >= mh - 2) ? cBorder : cBody;
                    ctx.drawPixel(mx + x, my + y, col);
                }
            }

            drawPillButton(ctx, mx + mw - 22, my + 6, 16, 16, 0xF800, 0xFFFF, "X");
            TextUtil::drawWrappedText(ctx, mx + 10, my + 8, "ORFANATO TAMA", cAccent, mw - 36, 12);

            if (!OrphanageManager::getInstance().isReady()) {
                int remSec = OrphanageManager::getInstance().getSecondsRemaining();
                String msg = "Los ninos del orfanato\ntodavia estan en camino.\n\nLlegaran en aprox:\n  " +
                             String(remSec) + " segundos.\n\nPor favor espera unos\nmomentos a que lleguen.";
                TextUtil::drawWrappedText(ctx, mx + 10, my + 32, msg.c_str(), cBorder, mw - 20, 110);
                drawPillButton(ctx, mx + 14, my + 148, mw - 28, 30, cGold, 0xFFFF, "ENTENDIDO");
                return;
            }

            const auto& list = OrphanageManager::getInstance().getCandidates();
            if (list.empty()) {
                TextUtil::drawWrappedText(ctx, mx + 10, my + 50, "No hay mas ninos por hoy.\nVuelve manana!", cBorder, mw - 20, 40);
                return;
            }

            TextUtil::drawWrappedText(ctx, mx + 8, my + 75, "<", (parent.carouselIndex > 0.2f) ? cBorder : 0xCE59, 10, 14);
            TextUtil::drawWrappedText(ctx, mx + mw - 14, my + 75, ">", (parent.carouselIndex < 1.8f) ? cBorder : 0xCE59, 10, 14);

            float curC = parent.carouselIndex;
            for (int i = 0; i < 3 && i < (int)list.size(); ++i) {
                float dist = (float)i - curC;
                if (fabsf(dist) > 1.35f) continue;

                // Separación horizontal de 70px entre niños
                int16_t spriteCenterX = 86 + (int16_t)(dist * 70.0f);
                int16_t spriteCenterY = my + 66; // Centrado en la ventana superior

                // Sombra ovalada adaptada a escala 2x
                for (int16_t sy = -3; sy <= 3; ++sy) {
                    for (int16_t sx = -20; sx <= 20; ++sx) {
                        if (sx * sx + sy * sy * 36 <= 400) {
                            ctx.drawPixel(spriteCenterX + sx, spriteCenterY + 44 + sy, 0xCE59);
                        }
                    }
                }

                // Renderizado a ESCALA 2X (48x48 -> 96x96 px) con Alpha Blending real (sin recuadro negro)
                auto tex = parent.orphanTextures[i];
                if (tex && tex->pixels) {
                    uint8_t f = parent.orphanCurrentFrame % parent.orphanFrames[i];
                    int16_t srcX0 = f * 48;
                    int16_t px0 = spriteCenterX - 48; // Centrado horizontal
                    int16_t py0 = spriteCenterY - 48; // Centrado vertical

                    for (int16_t dy = 0; dy < 48; ++dy) {
                        for (int16_t dx = 0; dx < 48; ++dx) {
                            uint32_t sIdx = dy * tex->width + (srcX0 + dx);
                            uint8_t a = tex->alpha ? tex->alpha[sIdx] : 255;
                            if (a == 0) continue; // Píxel 100% transparente: no pintar nada (evita recuadro negro)

                            uint16_t col = tex->pixels[sIdx];

                            // Escalar 2x2 píxeles en pantalla
                            for (int16_t sy = 0; sy < 2; ++sy) {
                                int16_t py = py0 + (dy * 2) + sy;
                                if (py < my + 24 || py >= my + 128) continue;

                                for (int16_t sx = 0; sx < 2; ++sx) {
                                    int16_t px = px0 + (dx * 2) + sx;
                                    if (px < mx + 6 || px >= mx + mw - 6) continue;

                                    if (a == 255) {
                                        ctx.framebuffer[py * ctx.width + px] = col;
                                    } else {
                                        uint16_t bg = ctx.framebuffer[py * ctx.width + px];
                                        ctx.framebuffer[py * ctx.width + px] = blendRGB565(bg, col, a);
                                    }
                                }
                            }
                        }
                    }
                }

                // Etiqueta del niño activo en el centro
                if (fabsf(dist) < 0.45f) {
                    String nTag = list[i].name + " (" + list[i].species + ")";
                    int16_t tw = nTag.length() * 6;
                    TextUtil::drawWrappedText(ctx, 86 - tw / 2, spriteCenterY + 48, nTag.c_str(), cAccent, 140, 10);
                    TextUtil::drawWrappedText(ctx, 36, spriteCenterY + 59, "[ TOCA PARA VER INFO ]", cGold, 110, 10);
                }
            }

            int activeSlot = (int)roundf(constrain(curC, 0.0f, 2.0f));
            for (int p = 0; p < 3; ++p) {
                int16_t dotX = 86 - 12 + (p * 12);
                int16_t dotY = my + 138;
                uint16_t dCol = (p == activeSlot) ? cBorder : 0xD69A;
                ctx.drawPixel(dotX, dotY, dCol); ctx.drawPixel(dotX + 1, dotY, dCol);
                ctx.drawPixel(dotX, dotY + 1, dCol); ctx.drawPixel(dotX + 1, dotY + 1, dCol);
            }

            if (parent.showOrphanDetailCard) {
                const auto& cand = list[activeSlot];
                int16_t fx = mx + 6, fy = my + 126, fw = mw - 12, fh = 82;
                for (int y = 0; y < fh; ++y) {
                    for (int x = 0; x < fw; ++x) {
                        uint16_t c = (x == 0 || x == fw - 1 || y == 0 || y == fh - 1) ? cBorder : 0xFFFF;
                        ctx.drawPixel(fx + x, fy + y, c);
                    }
                }

                String s1 = cand.name + " - " + cand.genome.personalityTag;
                String s2 = "Mente: " + cand.brainType + " | Etapa: " + stageToString(cand.stage);
                String s3 = "Hambre: " + String((int)cand.hunger) + "% | Apego: " + String((int)cand.trust) + "%";
                TextUtil::drawWrappedText(ctx, fx + 8, fy + 6, s1.c_str(), cAccent, fw - 16, 10);
                TextUtil::drawWrappedText(ctx, fx + 8, fy + 18, s2.c_str(), cBorder, fw - 16, 10);
                TextUtil::drawWrappedText(ctx, fx + 8, fy + 30, s3.c_str(), 0x31A6, fw - 16, 10);

                drawPillButton(ctx, fx + 10, fy + 44, fw - 20, 24, 0x54A8, 0xFFFF, "! ADOPTAR !");
            }

            if (parent.showOrphanBanner && parent.orphanBannerAlpha > 0.0f) {
                uint8_t a = (uint8_t)constrain(parent.orphanBannerAlpha, 0.0f, 255.0f);
                int16_t bx = mx + 6, by = my + 30, bw = mw - 12, bh = 156;

                for (int y = 0; y < bh; ++y) {
                    int16_t py = by + y;
                    for (int x = 0; x < bw; ++x) {
                        int16_t px = bx + x;
                        uint16_t col = (x < 2 || x >= bw - 2 || y < 2 || y >= bh - 2) ? cBorder : 0xFFFF;
                        uint16_t bg = ctx.framebuffer[py * ctx.width + px];
                        ctx.framebuffer[py * ctx.width + px] = blendRGB565(bg, col, a);
                    }
                }

                const char* msg = "bienvenido al orfanato de TAMA,\nhoy tenemos a tres pequenos que\nbuscan ser adoptados por un\npadre tan amable y cuidadoso\ncomo vos.";
                TextUtil::drawWrappedText(ctx, bx + 10, by + 16, msg, cBorder, bw - 20, 90, a);

                drawPillButton(ctx, bx + 16, by + 112, bw - 32, 28, cGold, 0xFFFF, "[ TOCA PARA VER ]");
            }
        }

        void drawPillButton(RenderContext& ctx, int16_t bx, int16_t by, int16_t bw, int16_t bh,
                            uint16_t fillRaw, uint16_t textCol, const char* label) {
            uint16_t cBorder = colorTunerCorrect565(DOMAIN_POPUP_DAY, 0x2104);
            uint16_t cFill   = colorTunerCorrect565(DOMAIN_POPUP_DAY, fillRaw);

            for (int16_t y = 0; y < bh; ++y) {
                for (int16_t x = 0; x < bw; ++x) {
                    uint16_t col = (x == 0 || x == bw - 1 || y == 0 || y == bh - 1) ? cBorder : cFill;
                    ctx.drawPixel(bx + x, by + y, col);
                }
            }
            int16_t tw = strlen(label) * 6;
            int16_t tx = bx + (bw - tw) / 2;
            int16_t ty = by + (bh - 7) / 2;
            TextUtil::drawWrappedText(ctx, tx, ty, label, textCol, bw, bh);
        }
    };

    std::shared_ptr<PlazaRenderObject> plazaRenderer = nullptr;
};
