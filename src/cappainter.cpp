/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later

    Changed in December 2026 for the NixOS fork; see README.md, "This fork".
*/

#include "cappainter.h"

#include "cap.h"
#include "catcher.h"
#include "scissor.h"
#include "snowlogging.h"

#include <QMatrix4x4>
#include <QPointF>
#include <QVector2D>
#include <QVector4D>

#ifndef SNOW_KWIN_LEGACY_API
#include <core/region.h>
#endif
#include <core/rendertarget.h>
#include <core/renderviewport.h>
#include <effect/effecthandler.h>
#include <opengl/glutils.h>

#include <algorithm>

namespace Snow
{

CapPainter::CapPainter() = default;

CapPainter::~CapPainter()
{
    if (!m_profile) {
        return;
    }

    // A texture is a handle in a GL context, and an effect is not unloaded with
    // one current. Making it current is what lets this go back rather than be
    // deleted against whatever context happens to be bound.
    KWin::effects->makeOpenGLContextCurrent();
    m_profile.reset();
}

KWin::GLTexture *CapPainter::profileTexture()
{
    if (!m_uploaded) {
        m_uploaded = true;
        m_profile = KWin::GLTexture::upload(capProfileImage());

        if (m_profile) {
            // Linear, because the body column is a gradient sampled at whatever
            // depth the snow happens to be standing at. The two columns are
            // always sampled dead on their own texel centres, so nothing bleeds
            // sideways between them.
            m_profile->setFilter(GL_LINEAR);
            // Clamped, because a Cap deeper or shallower than the profile runs
            // samples past its ends and must not wrap round to the other one.
            m_profile->setWrapMode(GL_CLAMP_TO_EDGE);
        } else {
            qCWarning(KWIN_EFFECT_SNOW) << "Could not upload the Cap profile; the snow will pile up unseen";
        }
    }

    return m_profile.get();
}

void CapPainter::paint(const KWin::RenderTarget &renderTarget, const KWin::RenderViewport &viewport,
                       const QMatrix4x4 &modelViewProjection, const Catcher &catcher,
                       const Settings &settings, qreal opacity, const KWinRegion &deviceRegion)
{
    if (!KWin::effects->isOpenGLCompositing() || opacity <= 0) {
        return;
    }

    // Nothing is being repainted, so nothing of this band can reach the screen:
    // the scissored render below over an empty region emits nothing whatever is
    // in the buffer. Said here rather than left to that, so the Cap's vertices
    // are not built to be thrown away.
    if (deviceRegion.isEmpty()) {
        return;
    }

    KWin::GLTexture *texture = profileTexture();
    if (!texture) {
        return;
    }

    buildCapMesh(catcher.snowline(), catcher.geometry(), settings.capStyle, catcher.hasRoundedCorners(),
                 settings.maxDepth, m_surface, m_mesh);
    if (m_mesh.isEmpty()) {
        return;
    }

    // An image uploaded into a texture arrives upside down, so a texture
    // coordinate goes through the texture's own matrix rather than being used
    // as it is.
    const QMatrix4x4 textureMatrix = texture->matrix(KWin::NormalizedCoordinates);

    // The model is in logical pixels and the projection is over device ones, so
    // this is the one place the scale factor of the output is applied -- and
    // the only reason a depth in logical pixels looks the same on every display.
    const qreal scale = viewport.scale();

    m_vertices.resize(m_mesh.size());
    for (qsizetype index = 0; index < m_mesh.size(); ++index) {
        const CapVertex &vertex = m_mesh.at(index);
        m_vertices[index] = KWin::GLVertex2D{
            .position = QVector2D(vertex.position.x() * scale, vertex.position.y() * scale),
            .texcoord = QVector2D(textureMatrix.map(vertex.texture)),
        };
    }

    KWin::ShaderManager *manager = KWin::ShaderManager::instance();
    KWin::GLShader *shader = manager->pushShader(KWin::ShaderTrait::MapTexture
                                                 | KWin::ShaderTrait::Modulate
                                                 | KWin::ShaderTrait::TransformColorspace);
    shader->setUniform(KWin::GLShader::Mat4Uniform::ModelViewProjectionMatrix, modelViewProjection);
    // The profile was painted in sRGB; what the output wants it in is the
    // render target's business, and on an HDR one it is not sRGB.
    shader->setColorspaceUniforms(KWin::ColorDescription::sRGB, renderTarget.colorDescription(),
                                  KWin::RenderingIntent::Perceptual);
    // A window fading in or out carries its snow with it. The profile image is
    // premultiplied and a modulation that scales all four channels alike leaves
    // it premultiplied.
    shader->setUniform(KWin::GLShader::Vec4Uniform::ModulationConstant,
                       QVector4D(opacity, opacity, opacity, opacity));

    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    // Clipped to what is being repainted, or a Cap standing in a part of the
    // buffer that already holds it is blended over itself; see FlakePainter.
    glEnable(GL_SCISSOR_TEST);
    texture->bind();

    KWin::GLVertexBuffer *vbo = KWin::GLVertexBuffer::streamingBuffer();
    vbo->reset();
    vbo->setVertices(m_vertices);
    vbo->render(scissorRegion(renderTarget, deviceRegion), GL_TRIANGLES, true);

    texture->unbind();
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    manager->popShader();
}

} // namespace Snow
