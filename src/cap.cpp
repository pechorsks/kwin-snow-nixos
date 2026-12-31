/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later

    Changed in December 2026 for the NixOS fork; see README.md, "This fork".
*/

#include "cap.h"

#include "snowline.h"

#include <QColor>
#include <QLinearGradient>
#include <QPainter>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace Snow
{

/*
    As with the Flake sprites in flakesprite.cpp, the numbers below are the
    published prototype's (spec: Reference), restated in logical pixels. The
    prototype is what "does this read as snow" is measured against, so a
    constant whose only justification is that it looked right over there says
    so.
*/

// What the `contour` style multiplies a Column's depth by: the floor, plus this
// much of the Column's own noise. Centred a little under 1, so the noise reads
// as an uneven top rather than as a pile that grew.
static constexpr qreal s_contourFloor = 0.72;
static constexpr qreal s_contourRange = 0.46;

// The deepest the `contour` style can draw a Column, as a multiple of what is
// standing there. It is over 1: the noise is centred a little below the depth
// and reaches a little above it, which is what makes an even pile read as an
// uneven one rather than as a shallower one.
static constexpr qreal s_contourCeiling = s_contourFloor + s_contourRange;

// Where the shading profile sits relative to the Catcher, in logical pixels: it
// starts this far above the deepest the snow can get, and runs to a little
// below the Catcher's top edge, so a Cap at the depth cap still has shadow left
// under it.
static constexpr qreal s_profileHeadStart = 6.0;
static constexpr qreal s_profileTail = 8.0;

// The snow itself, which is the flat fill the shading is laid over.
static const QColor s_capBody(248, 251, 255);

// The shadow under the leading edge: three stops down the profile, from nothing
// at the top through a knee to its full strength at the bottom. Blue-grey
// rather than black, because snow in shade takes the colour of the sky.
static const QColor s_shadowTop(180, 202, 232);
static const QColor s_shadowKnee(162, 188, 224);
static const QColor s_shadowFoot(126, 158, 204);
static constexpr qreal s_shadowKneeAt = 0.55;
static constexpr qreal s_shadowKneeAlpha = 0.24;
static constexpr qreal s_shadowFootAlpha = 0.55;

// The bright line along the leading edge, which is what reads as the lit top of
// the pile. Just short of opaque, for the same reason the Flakes are.
static const QColor s_capEdge(255, 255, 255);
static constexpr qreal s_capEdgeAlpha = 0.95;

// The shade a pile casts onto the frame under it.
static const QColor s_contactShadow(30, 48, 80);
static constexpr qreal s_contactShadowAlpha = 0.28;

qreal capCornerRamp(int column, int columnCount)
{
    const qreal fromLeft = (column + 0.5) / s_capCornerColumns;
    const qreal fromRight = (columnCount - column - 0.5) / s_capCornerColumns;
    // The smaller of the two, rather than the first that matches: on a Catcher
    // narrower than two ramps they overlap, and taking either one alone would
    // leave the Cap lopsided.
    return std::clamp(std::min(fromLeft, fromRight), 0.0, 1.0);
}

qreal capContourNoise(int column)
{
    // An integer hash rather than a random number: the same Column has to get
    // the same offset on every frame for the whole life of its Catcher, or the
    // top edge boils. See the header for why it is not an array.
    quint32 hash = quint32(column) * 2654435761u;
    hash ^= hash >> 15;
    hash *= 2246822519u;
    hash ^= hash >> 13;
    hash *= 3266489917u;
    hash ^= hash >> 16;
    return hash / qreal(std::numeric_limits<quint32>::max());
}

qreal capDepthAt(const Snowline &snowline, int column, CapStyle style, bool roundedCorners)
{
    qreal depth = snowline.depth(column);
    if (roundedCorners) {
        depth *= capCornerRamp(column, snowline.columnCount());
    }
    if (style == CapStyle::Contour) {
        depth *= s_contourFloor + capContourNoise(column) * s_contourRange;
    }
    return depth;
}

QList<qreal> capContour(const Snowline &snowline, CapStyle style, bool roundedCorners)
{
    const int count = snowline.columnCount();

    QList<qreal> contour;
    contour.reserve(count);

    for (int column = 0; column < count; ++column) {
        contour.append(capDepthAt(snowline, column, style, roundedCorners));
    }

    return contour;
}

bool capIsVisible(const Snowline &snowline)
{
    // The deepest Column, not the sum: a Snowline with one visible pile on it
    // and nothing else is worth drawing, and a wide one holding a hundredth of
    // a pixel everywhere is not.
    return snowline.maximumDepth() >= s_capVisibleDepth;
}

qreal capReferenceDepth(const Snowline &snowline, qreal maximumDepth)
{
    return std::max(maximumDepth, snowline.maximumDepth());
}

qreal capHeadroom(qreal maximumDepth)
{
    // The deepest the snow can stand, taken through the highest the `contour`
    // style's noise can lift it, plus the half of the leading edge's line drawn
    // above the contour and the feather above that -- and half a pixel of slack
    // rather than an exact bound to get wrong. This is a true bound: getting it
    // short does not look softer, it cuts the top off the Cap.
    return maximumDepth * s_contourCeiling + s_capEdgeWidth / 2 + s_capFeather + 0.5;
}

qreal capProfileTop(qreal maximumDepth)
{
    // Anchored at the depth cap, not at the ceiling capHeadroom() has to allow
    // for: the profile is a gradient and its top is its brightest stop, so the
    // sliver of a Cap that the noise lifts past the cap samples past the end of
    // it and is clamped to exactly that. Nothing is lost by it, and keeping the
    // anchor where the prototype put it keeps the shading the prototype's.
    return -(maximumDepth + s_profileHeadStart);
}

qreal capProfileSpan(qreal maximumDepth)
{
    return maximumDepth + s_profileHeadStart + s_profileTail;
}

/** Catmull-Rom through @a p1 and @a p2, at @a t from the first to the second. */
static qreal curve(qreal p0, qreal p1, qreal p2, qreal p3, qreal t)
{
    return 0.5 * (2 * p1 + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t
                  + (3 * p1 - p0 - 3 * p2 + p3) * t * t * t);
}

void capSurface(const Snowline &snowline, const QRectF &geometry, CapStyle style, bool roundedCorners,
                QList<QPointF> &surface)
{
    surface.resize(0);
    const int columns = snowline.columnCount();
    if (columns <= 0) {
        return;
    }

    const auto drawn = [&](int column) {
        return capDepthAt(snowline, std::clamp(column, 0, columns - 1), style, roundedCorners);
    };

    // The posts, as (x, depth): each Column at its centre, eased toward its
    // neighbours, and the Catcher's two edges closing them off -- at bare on a
    // window, where the corner ramp arrives there already, and at the edge
    // Column's depth on the ground, so it runs off the sides of the screen.
    const auto post = [&](int index) {
        if (index <= 0) {
            return QPointF(geometry.left(), roundedCorners ? 0.0 : drawn(0));
        }
        if (index > columns) {
            return QPointF(geometry.right(), roundedCorners ? 0.0 : drawn(columns - 1));
        }
        const int column = index - 1;
        const qreal x = std::min(geometry.right(), geometry.left() + snowline.columnCentre(column));
        return QPointF(x, 0.25 * drawn(column - 1) + 0.5 * drawn(column) + 0.25 * drawn(column + 1));
    };

    // The curve through the posts, never below bare nor above the deepest of
    // the four posts it is drawn from.
    const int posts = columns + 2;
    QPointF previous = post(0);
    QPointF here = post(0);
    QPointF next = post(1);
    surface.append(here);
    for (int index = 0; index + 1 < posts; ++index) {
        const QPointF after = post(index + 2);
        const qreal ceiling = std::max({previous.y(), here.y(), next.y(), after.y()});
        for (int step = 1; step <= s_capSubdivisions; ++step) {
            const qreal t = qreal(step) / s_capSubdivisions;
            const qreal depth = curve(previous.y(), here.y(), next.y(), after.y(), t);
            surface.append(QPointF(std::lerp(here.x(), next.x(), t), std::clamp(depth, 0.0, ceiling)));
        }
        previous = here;
        here = next;
        next = after;
    }
}

void buildCapMesh(const Snowline &snowline, const QRectF &geometry, CapStyle style, bool roundedCorners,
                  qreal maximumDepth, QList<QPointF> &surface, QList<CapVertex> &vertices)
{
    vertices.resize(0);
    capSurface(snowline, geometry, style, roundedCorners, surface);
    if (surface.isEmpty()) {
        return;
    }

    const qreal top = geometry.top();
    const qreal reference = capReferenceDepth(snowline, maximumDepth);
    const qreal profileTop = top + capProfileTop(reference);
    const qreal profileSpan = capProfileSpan(reference);

    const auto quad = [&vertices](int column, const std::array<QPointF, 4> &corners,
                                  const std::array<qreal, 4> &v) {
        const qreal u = (column + 0.5) / s_capProfileColumns;
        for (const int index : {0, 1, 2, 0, 2, 3}) {
            vertices.append(CapVertex{corners.at(index), QPointF(u, v.at(index))});
        }
    };
    // Calls @a draw for each piece of the contour with any snow on it, with the
    // height of the surface at its two ends.
    const auto forEachPiece = [&surface](const auto &draw) {
        for (qsizetype index = 0; index + 1 < surface.size(); ++index) {
            const QPointF &left = surface.at(index);
            const QPointF &right = surface.at(index + 1);
            if (left.y() > 0 || right.y() > 0) {
                draw(left, right);
            }
        }
    };
    // Where a Cap ends inside the Catcher: the underlap, tapering to nothing
    // where the contour reaches bare, or one landing would draw a stripe across
    // the whole Catcher.
    const auto foot = [top](const QPointF &point) {
        return top + std::min(s_capUnderlap, point.y());
    };
    const auto edgeHalf = [](const QPointF &point) {
        return std::min(s_capEdgeWidth / 2, point.y());
    };

    if (roundedCorners) {
        forEachPiece([&](const QPointF &left, const QPointF &right) {
            const qreal leftShade = std::min(1.0, left.y() / 2);
            const qreal rightShade = std::min(1.0, right.y() / 2);
            quad(s_capShadowColumn,
                 {QPointF(left.x(), foot(left)), QPointF(right.x(), foot(right)),
                  QPointF(right.x(), foot(right) + s_capShadow * rightShade),
                  QPointF(left.x(), foot(left) + s_capShadow * leftShade)},
                 {1 - leftShade, 1 - rightShade, 1, 1});
        });
    }

    // The band, shaded by where it is relative to the Catcher rather than to
    // the contour.
    forEachPiece([&](const QPointF &left, const QPointF &right) {
        const std::array<QPointF, 4> corners = {QPointF(left.x(), top - left.y()),
                                                QPointF(right.x(), top - right.y()),
                                                QPointF(right.x(), foot(right)), QPointF(left.x(), foot(left))};
        std::array<qreal, 4> v;
        for (int corner = 0; corner < 4; ++corner) {
            v[corner] = (corners[corner].y() - profileTop) / profileSpan;
        }
        quad(s_capBodyColumn, corners, v);
    });

    // The bright line along the leading edge, centred on the contour, and the
    // feather over it; both taper to nothing on bare snow.
    forEachPiece([&](const QPointF &left, const QPointF &right) {
        const qreal leftY = top - left.y();
        const qreal rightY = top - right.y();
        quad(s_capEdgeColumn,
             {QPointF(left.x(), leftY - edgeHalf(left)), QPointF(right.x(), rightY - edgeHalf(right)),
              QPointF(right.x(), rightY + edgeHalf(right)), QPointF(left.x(), leftY + edgeHalf(left))},
             {0.5, 0.5, 0.5, 0.5});
    });
    forEachPiece([&](const QPointF &left, const QPointF &right) {
        const qreal leftLine = top - left.y() - edgeHalf(left);
        const qreal rightLine = top - right.y() - edgeHalf(right);
        quad(s_capFeatherColumn,
             {QPointF(left.x(), leftLine - std::min(s_capFeather, left.y())),
              QPointF(right.x(), rightLine - std::min(s_capFeather, right.y())), QPointF(right.x(), rightLine),
              QPointF(left.x(), leftLine)},
             {0, 0, 1, 1});
    });
}

/** Premultiplied @a upper over premultiplied @a lower. */
static QRgb over(QRgb upper, QRgb lower)
{
    const int inverse = 255 - qAlpha(upper);
    if (inverse == 0 || lower == 0) {
        return upper;
    }
    const auto blend = [inverse](int above, int below) {
        return above + (below * inverse + 127) / 255;
    };
    return qRgba(blend(qRed(upper), qRed(lower)), blend(qGreen(upper), qGreen(lower)),
                 blend(qBlue(upper), qBlue(lower)), blend(qAlpha(upper), qAlpha(lower)));
}

QImage capImage(const Snowline &snowline, qreal width, CapStyle style, bool roundedCorners, qreal maximumDepth,
                qreal scale, const QImage &profile, qreal &rise)
{
    QList<QPointF> surface;
    capSurface(snowline, QRectF(0, 0, width, 0), style, roundedCorners, surface);
    const bool bare = std::none_of(surface.cbegin(), surface.cend(), [](const QPointF &point) {
        return point.y() > 0;
    });
    if (surface.size() < 2 || bare || width <= 0 || scale <= 0) {
        return {};
    }

    const qreal reference = capReferenceDepth(snowline, maximumDepth);
    const int above = int(std::ceil(capHeadroom(reference) * scale));
    const int below = int(std::ceil((s_capUnderlap + s_capShadow) * scale));
    rise = above / scale;
    QImage image(std::max(1, int(std::ceil(width * scale))), above + below, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    const qreal profileTop = capProfileTop(reference);
    const qreal profileSpan = capProfileSpan(reference);
    // A column of the profile at v, 0..1, filtered as the GPU filters it.
    const auto sample = [&profile](int column, qreal v) {
        const int last = profile.height() - 1;
        const qreal position = std::clamp(v * profile.height() - 0.5, 0.0, qreal(last));
        const int row = int(position);
        const qreal blend = position - row;
        const QRgb upper = reinterpret_cast<const QRgb *>(profile.constScanLine(row))[column];
        const QRgb lower = reinterpret_cast<const QRgb *>(profile.constScanLine(std::min(row + 1, last)))[column];
        const auto mix = [blend](int from, int to) {
            return int(std::lround(from + (to - from) * blend));
        };
        return qRgba(mix(qRed(upper), qRed(lower)), mix(qGreen(upper), qGreen(lower)),
                     mix(qBlue(upper), qBlue(lower)), mix(qAlpha(upper), qAlpha(lower)));
    };

    // The body is shaded by height alone, and the edge is one colour, so both
    // are sampled once rather than at every pixel.
    QList<QRgb> body(image.height());
    for (int py = 0; py < image.height(); ++py) {
        body[py] = sample(s_capBodyColumn, ((py + 0.5) / scale - rise - profileTop) / profileSpan);
    }
    const QRgb edge = sample(s_capEdgeColumn, 0.5);

    // The mesh is strips along the contour, so each column of pixels is the
    // layers of the mesh at that x, from the top down.
    qsizetype segment = 0;
    for (int px = 0; px < image.width(); ++px) {
        const qreal x = (px + 0.5) / scale;
        if (x >= width) {
            break;
        }
        while (segment + 2 < surface.size() && surface.at(segment + 1).x() <= x) {
            ++segment;
        }
        const QPointF &left = surface.at(segment);
        const QPointF &right = surface.at(segment + 1);
        const qreal along = right.x() > left.x() ? std::clamp((x - left.x()) / (right.x() - left.x()), 0.0, 1.0) : 0;
        const qreal depth = std::lerp(left.y(), right.y(), along);
        if (depth <= 0) {
            continue;
        }

        const qreal surfaceY = -depth;
        const qreal foot = std::min(s_capUnderlap, depth);
        const qreal half = std::min(s_capEdgeWidth / 2, depth);
        const qreal featherTop = surfaceY - half - std::min(s_capFeather, depth);
        const qreal shade = roundedCorners ? std::min(1.0, depth / 2) : 0;
        const qreal shadowEnd = foot + s_capShadow * shade;

        const int first = std::max(0, int(std::floor((featherTop + rise) * scale)));
        const int last = std::min(image.height() - 1,
                                  int(std::ceil((std::max(shadowEnd, surfaceY + half) + rise) * scale)));
        for (int py = first; py <= last; ++py) {
            const qreal y = (py + 0.5) / scale - rise;
            QRgb &pixel = reinterpret_cast<QRgb *>(image.scanLine(py))[px];
            if (y >= foot && y < shadowEnd) {
                pixel = over(sample(s_capShadowColumn, 1 - shade + (y - foot) / s_capShadow), pixel);
            }
            if (y >= surfaceY && y < foot) {
                pixel = over(body.at(py), pixel);
            }
            if (y >= surfaceY - half && y < surfaceY + half) {
                pixel = over(edge, pixel);
            }
            if (y >= featherTop && y < surfaceY - half) {
                pixel = over(sample(s_capFeatherColumn, (y - featherTop) / (surfaceY - half - featherTop)), pixel);
            }
        }
    }
    return image;
}

/** @a colour at @a alpha, which is how the prototype states its stops. */
static QColor withAlpha(QColor colour, qreal alpha)
{
    colour.setAlphaF(alpha);
    return colour;
}

QImage capProfileImage(int height)
{
    QImage image(s_capProfileColumns, std::max(1, height), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    const QRect body(s_capBodyColumn, 0, 1, image.height());
    const QRect edge(s_capEdgeColumn, 0, 1, image.height());

    QLinearGradient shadow(0, 0, 0, image.height());
    shadow.setColorAt(0.0, withAlpha(s_shadowTop, 0.0));
    shadow.setColorAt(s_shadowKneeAt, withAlpha(s_shadowKnee, s_shadowKneeAlpha));
    shadow.setColorAt(1.0, withAlpha(s_shadowFoot, s_shadowFootAlpha));

    QPainter painter(&image);
    // Fill then shade, in that order and in one column, which is the prototype
    // filling the band and clipping its gradient to it. Because both are flat
    // across the band, the two collapse into the single opaque ramp stored
    // here -- and a Cap into a single textured draw.
    painter.fillRect(body, s_capBody);
    painter.fillRect(body, shadow);
    painter.fillRect(edge, withAlpha(s_capEdge, s_capEdgeAlpha));
    painter.end();

    // The feather and the contact shadow are straight ramps of one colour's
    // alpha, written texel by texel so their ends are exactly clear and full.
    const int last = std::max(1, image.height() - 1);
    for (int row = 0; row < image.height(); ++row) {
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(row));
        const int feather = int(std::lround(255 * s_capEdgeAlpha * row / last));
        line[s_capFeatherColumn] = qPremultiply(qRgba(s_capEdge.red(), s_capEdge.green(), s_capEdge.blue(), feather));
        const int shadow = int(std::lround(255 * s_contactShadowAlpha * (last - row) / last));
        line[s_capShadowColumn] =
            qPremultiply(qRgba(s_contactShadow.red(), s_contactShadow.green(), s_contactShadow.blue(), shadow));
    }

    return image;
}

} // namespace Snow
