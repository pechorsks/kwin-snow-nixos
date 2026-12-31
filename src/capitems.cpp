/*
    SPDX-License-Identifier: GPL-2.0-or-later

    Added in December 2026 for the NixOS fork; see README.md, "This fork".
*/

#include "capitems.h"

#include "cap.h"
#include "catcher.h"
#include "kwincompat.h"
#include "settings.h"
#include "snowline.h"

#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <scene/imageitem.h>
#include <scene/itemrenderer.h>
#include <scene/windowitem.h>
#include <scene/workspacescene.h>

#include <QHashFunctions>

namespace Snow
{

// The snow piles slowly, so redrawing a Cap ten times a second is as good as
// every frame, and costs a fraction of it.
static constexpr std::chrono::milliseconds s_redrawInterval{100};

// Above the window's surface and decoration.
static constexpr int s_capZ = 1;

/**
 * A new image item under @a parent. From KWin 6.7 ImageItem draws itself; before
 * that the scene's renderer has to make the kind it can draw.
 */
template<typename Scene>
static std::unique_ptr<KWin::ImageItem> createImageItem(Scene *scene, KWin::Item *parent)
{
    if constexpr (requires(Scene *s, KWin::Item *p) { s->renderer()->createImageItem(p); }) {
        return scene->renderer()->createImageItem(parent);
    } else {
        return std::make_unique<KWin::ImageItem>(parent);
    }
}

/** Everything a Cap's image depends on, depths to a quarter pixel. */
static size_t signatureOf(const Catcher &catcher, qreal scale, const Settings &settings)
{
    const Snowline &snowline = catcher.snowline();
    const QRectF geometry = catcher.geometry();
    size_t hash = qHashMulti(0, geometry.width(), scale, int(settings.capStyle), settings.maxDepth,
                             catcher.hasRoundedCorners());
    for (int column = 0; column < snowline.columnCount(); ++column) {
        hash = qHashMulti(hash, qRound(snowline.depth(column) * 4));
    }
    return hash;
}

CapItems::CapItems(QObject *parent)
    : QObject(parent)
    , m_profile(capProfileImage())
{
    // Sent while the window and its item are both still there.
    connect(KWin::effects, &KWin::EffectsHandler::windowDeleted, this, [this](KWin::EffectWindow *window) {
        remove(window);
    });
}

CapItems::~CapItems()
{
    clear();
}

void CapItems::beginPass()
{
    for (auto &[window, cap] : m_caps) {
        cap.shown = false;
    }
}

void CapItems::show(const Catcher &catcher, const Settings &settings)
{
    KWin::EffectWindow *window = catcher.window();
    if (!window || !window->windowItem()) {
        return;
    }

    const QRectF geometry = catcher.geometry();
    const qreal scale = window->screen() ? window->screen()->scale() : 1.0;
    Cap &cap = m_caps[window];
    cap.shown = true;

    const size_t signature = signatureOf(catcher, scale, settings);
    const auto now = std::chrono::steady_clock::now();
    const bool resized = !cap.item || cap.size != geometry.size() || cap.scale != scale;
    if (signature != cap.signature && (resized || now - cap.drawn >= s_redrawInterval)) {
        qreal rise = 0;
        const QImage image = capImage(catcher.snowline(), geometry.width(), settings.capStyle,
                                      catcher.hasRoundedCorners(), settings.maxDepth, scale, m_profile, rise);
        if (image.isNull()) {
            remove(window);
            return;
        }
        if (!cap.item) {
            cap.item = createImageItem(KWin::effects->scene(), window->windowItem());
            cap.item->setZ(s_capZ);
        }
        cap.item->setImage(image);
        cap.item->setSize(QSizeF(image.size()) / scale);
        cap.size = geometry.size();
        cap.scale = scale;
        cap.rise = rise;
        cap.signature = signature;
        cap.drawn = now;
        // Whatever captures the window -- Wobbly Windows, Magic Lamp, a
        // thumbnail -- only captures it again once it says it has changed.
        Q_EMIT window->windowDamaged(window);
    }

    if (cap.item) {
        // A floating Panel catches on what it paints, inside its window.
        const QPointF offset = geometry.topLeft() - QRectF(window->frameGeometry()).topLeft();
        cap.item->setPosition(offset - QPointF(0, cap.rise));
    }
}

void CapItems::endPass()
{
    for (auto it = m_caps.begin(); it != m_caps.end();) {
        // A closing window has lost its Catcher already; keep its snow on it.
        if (it->second.shown || it->first->isDeleted()) {
            ++it;
            continue;
        }
        KWin::effects->makeOpenGLContextCurrent();
        it = m_caps.erase(it);
    }
}

void CapItems::clear()
{
    if (!m_caps.empty()) {
        KWin::effects->makeOpenGLContextCurrent(); // the items hold textures
        m_caps.clear();
    }
}

void CapItems::remove(KWin::EffectWindow *window)
{
    if (const auto it = m_caps.find(window); it != m_caps.end()) {
        KWin::effects->makeOpenGLContextCurrent();
        m_caps.erase(it);
    }
}

} // namespace Snow
