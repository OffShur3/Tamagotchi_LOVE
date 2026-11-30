// src/Game.cpp
#include "Game.h"
#include "render/SceneManager.h"
#include "assets/AssetManager.h"
#include "core/touch_axs5106.h"
#include "core/PlayerManager.h"
#include <Arduino.h>

Game::Game(uint16_t width, uint16_t height) 
    : renderer(width, height), lastFrameTime(0) {}

void Game::init() {
    lastFrameTime = millis();
    renderer.clear(0x0000);

    // 1. Asignar búfer de transición deslizante en PSRAM (Zero-Load)
    size_t screenBytes = 172 * 320 * sizeof(uint16_t);
    transitionBuffer = (uint16_t*)heap_caps_malloc(screenBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    // 2. PRECARGA EN SEGUNDO PLANO DE LA PLAZA: Carga el fondo pesado una sola vez a la PSRAM
    AssetManager::getInstance().getTexture("/tama/ui/Plaza/bg_plaza.png");
    AssetManager::getInstance().getTexture("/tama/ui/Plaza/icons_plaza.png");
    Serial.println("[PARK-CACHE] Fondo e iconos de la Plaza precargados en PSRAM con exito.");

    if (renderer.hasBackgroundBuffer()) {
        auto bgTex = AssetManager::getInstance().getTexture("/tama/ui/bg_main.png");
        if (bgTex) {
            renderer.drawToBackground(bgTex, 0, 0);
            bgTex = nullptr;
            AssetManager::getInstance().clearUnused();
        }
    } else {
        uint16_t* fb = renderer.getFramebuffer();
        if (fb && AssetManager::getInstance().loadPNGDirectToBuffer("/tama/ui/bg_main.png", fb)) {
            int16_t petW = 48 * 3;
            int16_t petH = 48 * 3;
            renderer.savePetBackingStore((172 - petW) / 2, (320 - petH) / 2, petW, petH);
        }
    }

    pet.init();
    petScene = std::make_shared<PetScene>(pet);

    // Cableado para edición del nombre del JUGADOR desde la pestaña SIS
    petScene->setOnEditPlayerName([this]() {
        Serial.println("[KERNEL] Solicitud de cambio de nombre de jugador...");
        nameSelectScene = std::make_shared<NameSelectScene>([this](const String& newOwner) {
            Serial.printf("[PLAYER] Dueno actualizado: %s. Regresando a PetScene...\n", newOwner.c_str());
            SceneManager::getInstance().changeScene(petScene);
            nameSelectScene = nullptr;
        }, PlayerManager::getInstance().getOwnerName(), "DUENO DEL TAMA", true);

        SceneManager::getInstance().changeScene(nameSelectScene);
    });

    // Cableado para abrir la Plaza Mii con deslizamiento animado suave
    petScene->setOnOpenPlaza([this]() {
        openParkScene(true);
    });

    // Verificación de Primer Arranque (Onboarding del Jugador)
    if (!PlayerManager::getInstance().hasProfile()) {
        Serial.println("[KERNEL] Sin perfil previo: Iniciando Onboarding en NameSelectScene...");
        nameSelectScene = std::make_shared<NameSelectScene>([this](const String& newOwner) {
            Serial.printf("[ONBOARDING] Dueno registrado: %s. Transicionando a PetScene...\n", newOwner.c_str());
            SceneManager::getInstance().changeScene(petScene);
            nameSelectScene = nullptr;
        }, "", "¿QUIEN SOS?", true);
        SceneManager::getInstance().changeScene(nameSelectScene);
    } else {
        Serial.printf("[KERNEL] Bienvenido de nuevo, \"%s\". Iniciando mascota...\n", 
                      PlayerManager::getInstance().getOwnerName().c_str());
        SceneManager::getInstance().changeScene(petScene);
    }
}

void Game::handleInput() {
    uint16_t tx = 0, ty = 0;
    auto curScene = SceneManager::getInstance().getCurrentScene();

    if (touch_read(tx, ty)) {
        if (curScene) {
            curScene->onTouch(tx, ty);
        }
    } else {
        if (curScene) {
            curScene->onTouchReleased();
        }
    }
}

void Game::tick() {
    uint32_t currentTime = millis();
    float dt = (currentTime - lastFrameTime) / 1000.0f;
    lastFrameTime = currentTime;

    if (dt > 0.2f) dt = 0.2f;

    handleInput();

    // Solo la mascota activa en PetScene cambia de estado biológico; en Plaza o Selector queda en pausa
    // Actualizar generación lenta de candidatos del orfanato en segundo plano
    OrphanageManager::getInstance().update(dt);

    if (!nameSelectScene && !parkScene) {
        pet.update(dt);
        renderer.setNightMode(!pet.isLightOn());
    } else {
        renderer.setNightMode(false);
    }

    if (isTransitioning) {
        transitionProgress += (dt / transitionDuration);
        if (transitionProgress >= 1.0f) {
            transitionProgress = 1.0f;
            isTransitioning = false;
            SceneManager::getInstance().changeScene(parkScene);
        }
        renderTransitionSlide();
        return;
    }

    SceneManager::getInstance().update(dt);

    auto currentScene = SceneManager::getInstance().getCurrentScene();
    if (currentScene) {
        renderer.render(currentScene->getObjects());
    }
}

void Game::flush(Arduino_GFX* display) {
    if (!display) return;
    display->draw16bitRGBBitmap(0, 0, renderer.getFramebuffer(), renderer.getWidth(), renderer.getHeight());
}

void Game::saveGame() { pet.save(); }
void Game::resetGame() { pet.reset(); }
void Game::redraw() {}
void Game::printStats() const { pet.printStats(); }
void Game::onTimeSynced() { pet.catchUpTime(); }

void Game::renderTransitionSlide() {
    if (!petScene || !parkScene || !transitionBuffer) return;

    uint16_t w = renderer.getWidth();
    uint16_t h = renderer.getHeight();
    uint16_t* fb = renderer.getFramebuffer();

    // Curva de interpolación cúbica (Ease-Out) para una aceleración y frenada ultra suave
    float t = transitionProgress;
    float ease = 1.0f - powf(1.0f - t, 3.0f);
    int16_t offset = (int16_t)(ease * (float)w); // 0 a 172 píxeles

    // 1. Renderizar la escena saliente (Habitación) en transitionBuffer
    renderer.render(petScene->getObjects());
    memcpy(transitionBuffer, fb, w * h * sizeof(uint16_t));

    // 2. Renderizar la escena entrante (Plaza Mii precargada) en fb
    renderer.render(parkScene->getObjects());

    // 3. Componer el barrido horizontal en el framebuffer principal
    for (int16_t y = 0; y < h; ++y) {
        uint16_t* dst = &fb[y * w];
        uint16_t* srcRoom = &transitionBuffer[y * w];

        // Mover la habitación hacia la izquierda
        for (int16_t x = 0; x < w - offset; ++x) {
            dst[x] = srcRoom[x + offset];
        }
        // La Plaza entra asomándose desde el borde derecho
        for (int16_t x = w - offset; x < w; ++x) {
            // El contenido de la Plaza ya fue renderizado en fb
            dst[x] = fb[y * w + (x - (w - offset))];
        }
    }
}

bool Game::hasOtherPetsInPlaza() const {
    auto ids = Pet::listSavedPetIds();
    String active = pet.getPetId();
    for (const auto& id : ids) {
        if (id != active) return true;
    }
    return false;
}

void Game::handlePetDeathResolution() {
    String deadPetId = pet.getPetId();
    String deadPath = "/config/pets/" + deadPetId + ".json";

    // 1. Destrucción física inmediata del archivo en SD
    if (SD_MMC.exists(deadPath)) {
        SD_MMC.remove(deadPath);
        Serial.printf("[DEATH] Mascota %s eliminada fisicamente de la SD (%s).\n", deadPetId.c_str(), deadPath.c_str());
    }

    // 2. Limpiar texturas de memoria para no dejar rastros en caché
    AssetManager::getInstance().clearAll();

    // 3. Obtener lista actualizada de supervivientes en la SD
    auto remainingIds = Pet::listSavedPetIds();

    if (!remainingIds.empty()) {
        Pet::setActivePetId(remainingIds[0]);
        pet.loadById(remainingIds[0]);

        if (parkScene) {
            parkScene = nullptr;
        }

        Serial.printf("[DEATH] Quedan %d supervivientes en la Plaza. Abriendo Plaza limpia sin el fallecido...\n", (int)remainingIds.size());
        openParkScene(false);
    } else {
        Serial.println("[DEATH] No quedan mas mascotas en la Plaza. Inicializando nuevo huevo...");
        Pet::setActivePetId("pet_001");
        pet.reset();
        if (petScene) {
            petScene->forceTextureUpdate();
        }
        SceneManager::getInstance().changeScene(petScene);
    }
}

void Game::openParkScene(bool animated) {
    pet.save();
    pet.save(); // Guardar estado exacto de la mascota actual antes de ir a la Plaza
    parkScene = std::make_shared<ParkScene>(
        // 1. Callback al elegir "LLEVAR DE PASEO"
        [this](const String& chosenPetId) {
            Serial.printf("[PLAZA] Llevando de paseo a: %s\n", chosenPetId.c_str());
            pet.save();
            pet.loadById(chosenPetId);
            if (petScene) petScene->forceTextureUpdate();
            SceneManager::getInstance().changeScene(petScene);
            parkScene = nullptr;
        },
        // 2. Callback al elegir "CAMBIAR NOMBRE" de un Tama en la Plaza (NO TOCA PlayerManager)
        [this](const String& targetPetId, const String& curName) {
            nameSelectScene = std::make_shared<NameSelectScene>([this, targetPetId](const String& chosenTamaName) {
                Pet temp;
                if (temp.loadById(targetPetId)) {
                    temp.setPetName(chosenTamaName);
                    Serial.printf("[TAMA-RENAME] Tama %s renombrado a: %s\n", targetPetId.c_str(), chosenTamaName.c_str());
                }
                if (pet.getPetId() == targetPetId) {
                    pet.loadById(targetPetId);
                }
                nameSelectScene = nullptr;
                openParkScene();
            }, curName, "NOMBRE DEL TAMA", false);
            SceneManager::getInstance().changeScene(nameSelectScene);
        },
        // 3. Callback botón "< PASEO" (volver con la mascota actual)
        [this]() {
            SceneManager::getInstance().changeScene(petScene);
            parkScene = nullptr;
        }
    );
    if (animated && transitionBuffer) {
        isTransitioning = true;
        transitionProgress = 0.0f;
    } else {
        SceneManager::getInstance().changeScene(parkScene);
    }
}
