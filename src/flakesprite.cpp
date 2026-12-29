/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later

    Changed in December 2026 for the NixOS fork; see README.md, "This fork".
*/

#include "flakesprite.h"

#include <QPainter>
#include <QPolygonF>
#include <QRadialGradient>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>

namespace Snow
{

/*
    As with the simulation in snowfall.cpp, the numbers below are the published
    prototype's (spec: Reference), restated in logical pixels. The prototype is
    what "does this read as snow" is measured against, so a constant whose only
    justification is that it looked right over there says so.
*/

// How wide a sprite is drawn, as a multiple of the Flake's radius. The radius
// is the Flake's own scale; the sprite image is mostly falloff around it, so
// the square it fills is several times larger. Crystal is the tighter of the
// two because its arms reach nearly to the edge of its image where the blob's
// gradient has long since faded out.
static constexpr qreal s_blobSpan = 4.2;
static constexpr qreal s_crystalSpan = 3.4;

// Under the `depth` Flake style, how much of its radius a Flake at the far
// plane keeps and how much more it gains by the near one. The same shape as the
// fall speed and the landing mass in snowfall.cpp, and for the same reason: one
// z, read consistently everywhere, is what makes the parallax hold together.
static constexpr qreal s_farRadiusFactor = 0.55;
static constexpr qreal s_radiusFactorRange = 1.0;

// And the same for opacity: distant snow is fainter as well as smaller and
// slower, which is most of what sells the depth.
static constexpr qreal s_farOpacity = 0.3;
static constexpr qreal s_opacityRange = 0.7;

// What `blob` and `crystal` draw at instead, where every Flake is at the same
// distance. Slightly short of opaque, so snow reads as snow rather than as
// paint.
static constexpr qreal s_flatOpacity = 0.9;

// The design size of each sprite image, in pixels before supersampling, and the
// prototype units every measurement below is in.
static constexpr int s_blobExtent = 32;
static constexpr int s_crystalExtent = 48;

// The blob's gradient: opaque white in the middle, a touch of the blue-white
// snow colour through the shoulder, and gone by the rim.
static const QColor s_blobCore(255, 255, 255);
static const QColor s_blobBody(244, 248, 251);
static constexpr qreal s_blobShoulder = 0.45;
static constexpr qreal s_blobShoulderAlpha = 0.85;

// A crystal, in its own 48x48 image with the origin at the centre: six arms
// reaching `arm` up, each carrying a pair of branches at the distances in
// `branches`, angled up and out by `branch` in both directions.
struct CrystalShape {
    qreal arm;
    qreal armWidth;
    qreal branch;
    qreal branchWidth;
    std::span<const qreal> branches;
};

static constexpr int s_crystalArms = 6;
static constexpr int s_crystalInk = 242; // 0.95 alpha, as the prototype has it

// The prototype's crystal.
static constexpr qreal s_detailedBranches[] = {13.0, 8.0};
static constexpr CrystalShape s_detailedCrystal{
    .arm = 19.0,
    .armWidth = 2.6,
    .branch = 5.5,
    .branchWidth = 1.8,
    .branches = s_detailedBranches,
};

// And the one for small sizes, which is not the prototype's: tuned by eye at 9
// to 17 device pixels, where the branches have to be short and far out for
// there to be any dark left between the arms. The arm is shorter by what its
// thicker round cap adds, so both crystals reach 20.3 from the centre.
static constexpr qreal s_smallBranches[] = {12.5};
static constexpr CrystalShape s_smallCrystal{
    .arm = 18.1,
    .armWidth = 4.4,
    .branch = 4.5,
    .branchWidth = 3.2,
    .branches = s_smallBranches,
};

// The drawn size, in device pixels, from which a crystal gets its detail. Here
// the detailed one's arms are 1.3 pixels wide and its branches 0.9; much below
// it the two pairs of branches run into each other.
static constexpr qreal s_detailedCrystalSize = 24.0;

// The coarsest mipmap level each crystal is drawn from, in texels across. The
// small one is drawn at 9 to 24 device pixels and the detailed one from there
// up, so neither is shrunk by much more than the two texels a pixel that linear
// filtering can average. One level finer and the smallest Flakes start to
// flicker and break up as they turn; one coarser and they blur.
static constexpr int s_smallCrystalCoarsest = 24;
static constexpr int s_detailedCrystalCoarsest = 48;

/*
    The `realistic` style. Designs are drawn in a cell's own pixels with the
    origin at its centre, and reach no further than 48 from it, which leaves
    s_atlasMargin clear for the mipmaps.
*/

// How wide a `realistic` sprite is, as a multiple of the radius: a design
// fills three quarters of its cell.
static constexpr qreal s_realisticSpan = 5.2;

// How far a near crystal is turned from face-on as it flutters: enough to read
// as three-dimensional, never so far that it becomes a sliver.
static constexpr qreal s_flutterTilt = 0.8;

// Where the rows begin in z, after the far one: mostly soft distant flakes,
// with the detailed crystals the nearest few.
static constexpr qreal s_tierLimits[s_atlasTiers - 1] = {0.35, 0.65, 0.85};

// Per row, far to near: opacity, and the strength of the blue-grey halo.
static constexpr qreal s_tierOpacity[s_atlasTiers] = {0.6, 0.75, 0.9, 0.97};
static constexpr qreal s_tierHalo[s_atlasTiers] = {0.16, 0.2, 0.75, 0.8};
static const QColor s_haloColor(84, 116, 170);

int flakeTier(qreal z)
{
    int tier = 0;
    while (tier < s_atlasTiers - 1 && z >= s_tierLimits[tier]) {
        ++tier;
    }
    return tier;
}

int flakeVariant(const Flake &flake)
{
    // From the sway phase, drawn at spawn and unchanged during the fall, rather
    // than a random number of its own, which would move every value a seeded
    // Snowfall draws after it.
    const int variant = int(std::fmod(std::abs(flake.swayPhase) * 997.0, double(s_atlasVariants)));
    return std::clamp(variant, 0, s_atlasVariants - 1);
}

QRectF atlasCell(int tier, int variant)
{
    return QRectF(qreal(variant) / s_atlasVariants, qreal(tier) / s_atlasTiers, 1.0 / s_atlasVariants,
                  1.0 / s_atlasTiers);
}

/** A soft round glow: white at the middle, blue-white and gone at @a radius. */
static void paintGlow(QPainter &painter, const QPointF &centre, qreal radius, qreal alpha)
{
    const auto shade = [alpha](int red, int green, int blue, qreal strength) {
        QColor color(red, green, blue);
        color.setAlphaF(std::clamp(alpha * strength, 0.0, 1.0));
        return color;
    };
    QRadialGradient gradient(centre, radius);
    gradient.setColorAt(0.0, shade(255, 255, 255, 1.0));
    gradient.setColorAt(0.4, shade(250, 252, 255, 0.8));
    gradient.setColorAt(0.72, shade(232, 240, 252, 0.28));
    gradient.setColorAt(1.0, shade(232, 240, 252, 0.0));
    painter.setPen(Qt::NoPen);
    painter.setBrush(gradient);
    painter.drawEllipse(centre, radius, radius);
}

/** A hexagon of @a radius with a corner on each of the six arms. */
static QPolygonF hexagon(const QPointF &centre, qreal radius)
{
    QPolygonF polygon;
    for (int corner = 0; corner < 6; ++corner) {
        const qreal angle = corner * std::numbers::pi / 3;
        polygon << centre + radius * QPointF(std::sin(angle), -std::cos(angle));
    }
    return polygon;
}

/** One lump of a clump: where, in degrees from up and distance, and how big. */
struct Lump {
    qreal angle;
    qreal distance;
    qreal radius;
};

static constexpr Lump s_lumps[s_atlasVariants][5] = {
    {{12, 11, 24}, {83, 17, 17}, {150, 9, 22}, {228, 18, 16}, {300, 13, 20}},
    {{40, 16, 19}, {118, 8, 24}, {172, 19, 15}, {262, 12, 21}, {338, 17, 16}},
    {{5, 18, 16}, {65, 10, 22}, {160, 14, 21}, {214, 9, 23}, {290, 19, 15}},
    {{25, 9, 23}, {105, 18, 16}, {190, 12, 20}, {247, 17, 17}, {318, 10, 21}},
};

// Several overlapping glows at uneven places, so a clump reads as an irregular
// soft flake rather than a shape.
static void paintClump(QPainter &painter, int variant)
{
    paintGlow(painter, QPointF(), 30, 0.8);
    for (const Lump &lump : s_lumps[variant]) {
        const qreal angle = lump.angle * std::numbers::pi / 180;
        paintGlow(painter, lump.distance * QPointF(std::sin(angle), -std::cos(angle)), lump.radius, 0.6);
    }
}

/** A pair of side branches, this far out along an arm and this long. */
struct Branch {
    qreal along;
    qreal length;
};

/** A six-fold crystal: identical arms, and what sits at its centre and ends. */
struct Dendrite {
    qreal arm = 0;
    qreal armWidth = 0;
    qreal branchWidth = 0;
    std::array<Branch, 6> branches{};
    /** Radius of the filled hexagon at the centre. */
    qreal core = 0;
    /** Radius of a hexagonal ring round it, 0 for none. */
    qreal ring = 0;
    /** Radius of a translucent ridged plate, 0 for none. */
    qreal plate = 0;
    /** Radius of a small plate at the end of each arm, 0 for none. */
    qreal tip = 0;
};

static constexpr Dendrite s_simpleCrystals[s_atlasVariants] = {
    {.arm = 40, .armWidth = 8.5, .branchWidth = 7, .branches = {{{21, 14}}}, .core = 11},
    {.arm = 40, .armWidth = 8, .branchWidth = 6.5, .branches = {{{16, 11}, {29, 9}}}, .core = 6, .ring = 13},
    {.arm = 39, .armWidth = 8.5, .branchWidth = 7, .branches = {{{27, 12}}}, .core = 14},
    {.arm = 40, .armWidth = 8.5, .branchWidth = 7, .branches = {{{18, 16}}}, .core = 9},
};

static constexpr Dendrite s_detailedCrystals[s_atlasVariants] = {
    // A stellar dendrite: three pairs of branches, shorter toward the tips.
    {.arm = 45, .armWidth = 5, .branchWidth = 3.8, .branches = {{{13, 11}, {23, 14}, {33, 10}}}, .core = 5, .ring = 10},
    // A fern: many fine branches, tapering.
    {.arm = 45, .armWidth = 4.4, .branchWidth = 3.2,
     .branches = {{{9, 8}, {15, 12}, {21, 12}, {27, 10}, {33, 8}, {39, 5}}}, .core = 4},
    // A sectored plate: a ridged hexagon with short arms ending in plates.
    {.arm = 39, .armWidth = 4.8, .branchWidth = 3.6, .branches = {{{31, 7}}}, .core = 4, .ring = 12, .plate = 23,
     .tip = 7},
    // A star with broad plates at the ends of its arms.
    {.arm = 38, .armWidth = 5.2, .branchWidth = 4, .branches = {{{19, 13}}}, .core = 5, .ring = 11, .tip = 9},
};

static void paintDendrite(QPainter &painter, const Dendrite &design)
{
    const QColor ink(255, 255, 255);
    const QColor pane(232, 242, 255, 120);
    const auto pen = [&ink](qreal width) {
        return QPen(ink, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    };

    if (design.plate > 0) {
        painter.setPen(pen(3));
        painter.setBrush(pane);
        const QPolygonF plate = hexagon(QPointF(), design.plate);
        painter.drawPolygon(plate);
        for (const QPointF &corner : plate) {
            painter.drawLine(QPointF(), corner);
        }
    }

    for (int arm = 0; arm < 6; ++arm) {
        painter.save();
        painter.rotate(arm * 60);

        painter.setPen(pen(design.armWidth));
        painter.drawLine(QPointF(), QPointF(0, -design.arm));

        painter.setPen(pen(design.branchWidth));
        for (const Branch &branch : design.branches) {
            if (branch.length <= 0) {
                continue;
            }
            // Branches leave an arm at sixty degrees, as ice grows them.
            const QPointF root(0, -branch.along);
            const qreal across = branch.length * std::sin(std::numbers::pi / 3);
            const qreal up = -branch.length * std::cos(std::numbers::pi / 3);
            painter.drawLine(root, root + QPointF(across, up));
            painter.drawLine(root, root + QPointF(-across, up));
        }

        if (design.tip > 0) {
            painter.setPen(pen(2.6));
            painter.setBrush(pane);
            painter.drawPolygon(hexagon(QPointF(0, -design.arm), design.tip));
        }
        painter.restore();
    }

    if (design.ring > 0) {
        painter.setPen(pen(3));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolygon(hexagon(QPointF(), design.ring));
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink);
    painter.drawPolygon(hexagon(QPointF(), design.core));
}

/** @a alpha, @a side square, blurred by a box @a radius pixels each way. */
static void boxBlur(std::vector<float> &alpha, std::vector<float> &scratch, int side, int radius)
{
    const float norm = 1.0f / (2 * radius + 1);
    const auto pass = [side, radius, norm](const std::vector<float> &from, std::vector<float> &to, int step,
                                           int stride) {
        for (int line = 0; line < side; ++line) {
            const int start = line * stride;
            float sum = 0;
            for (int i = 0; i <= radius; ++i) {
                sum += from[start + i * step];
            }
            for (int i = 0; i < side; ++i) {
                to[start + i * step] = sum * norm;
                if (i + radius + 1 < side) {
                    sum += from[start + (i + radius + 1) * step];
                }
                if (i - radius >= 0) {
                    sum -= from[start + (i - radius) * step];
                }
            }
        }
    };
    pass(alpha, scratch, 1, side); // across
    pass(scratch, alpha, side, 1); // down
}

/** A blurred blue-grey copy of @a shape's coverage, to set it off against light windows. */
static QImage haloOf(const QImage &shape, qreal strength)
{
    const int side = shape.width();
    std::vector<float> alpha(side * side);
    std::vector<float> scratch(side * side);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            alpha[y * side + x] = qAlpha(shape.pixel(x, y)) / 255.0f;
        }
    }
    // Three box blurs come out close to a Gaussian one.
    for (int pass = 0; pass < 3; ++pass) {
        boxBlur(alpha, scratch, side, 2);
    }

    QImage halo(side, side, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < side; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(halo.scanLine(y));
        for (int x = 0; x < side; ++x) {
            const qreal coverage = std::min(1.0, alpha[y * side + x] * 2.2);
            const int a = int(std::lround(coverage * strength * 255));
            line[x] = qPremultiply(qRgba(s_haloColor.red(), s_haloColor.green(), s_haloColor.blue(), a));
        }
    }
    return halo;
}

QImage atlasImage()
{
    QImage atlas(s_atlasCell * s_atlasVariants, s_atlasCell * s_atlasTiers, QImage::Format_ARGB32_Premultiplied);
    atlas.fill(Qt::transparent);

    for (int tier = 0; tier < s_atlasTiers; ++tier) {
        for (int variant = 0; variant < s_atlasVariants; ++variant) {
            QImage shape(s_atlasCell, s_atlasCell, QImage::Format_ARGB32_Premultiplied);
            shape.fill(Qt::transparent);
            {
                QPainter painter(&shape);
                painter.setRenderHint(QPainter::Antialiasing);
                painter.translate(s_atlasCell / 2.0, s_atlasCell / 2.0);
                switch (tier) {
                case 0:
                    paintGlow(painter, QPointF(), 34 + 3 * variant, 1.0);
                    break;
                case 1:
                    paintClump(painter, variant);
                    break;
                case 2:
                    paintDendrite(painter, s_simpleCrystals[variant]);
                    break;
                default:
                    paintGlow(painter, QPointF(), 20, 0.35);
                    paintDendrite(painter, s_detailedCrystals[variant]);
                    break;
                }
            }

            QImage cell = haloOf(shape, s_tierHalo[tier]);
            {
                QPainter painter(&cell);
                painter.drawImage(0, 0, shape);
            }

            QPainter painter(&atlas);
            painter.setOpacity(s_tierOpacity[tier]);
            painter.drawImage(variant * s_atlasCell, tier * s_atlasCell, cell);
        }
    }
    return atlas;
}

qreal flakeOpacity(qreal z, FlakeStyle style)
{
    // The atlas has each distance's opacity in it already.
    if (style == FlakeStyle::Realistic) {
        return 1.0;
    }
    if (style != FlakeStyle::Depth) {
        return s_flatOpacity;
    }
    return s_farOpacity + s_opacityRange * z;
}

FlakeSprite spriteFor(const Flake &flake, FlakeStyle style, bool tumble)
{
    const bool parallax = hasParallax(style);
    const qreal radius = parallax
        ? flake.radius * (s_farRadiusFactor + s_radiusFactorRange * flake.z)
        : flake.radius;

    FlakeSprite sprite;
    sprite.size = radius * (style == FlakeStyle::Crystal     ? s_crystalSpan
                            : style == FlakeStyle::Realistic ? s_realisticSpan
                                                             : s_blobSpan);
    sprite.opacity = flakeOpacity(flake.z, style);
    // A blob is round and a depth-cued blob is the same blob; turning either
    // would cost a trigonometric pair per Flake per frame to produce exactly
    // the image it already had.
    sprite.rotation = style == FlakeStyle::Crystal ? flake.rotation : 0.0;
    // The same goes for tilting: only a crystal has a face to turn away.
    if (style == FlakeStyle::Crystal && tumble) {
        sprite.tiltX = flake.tiltX;
        sprite.tiltY = flake.tiltY;
    }
    if (style == FlakeStyle::Realistic) {
        sprite.tier = flakeTier(flake.z);
        sprite.variant = flakeVariant(flake);
        // The far row is round, and turning it would change nothing.
        if (sprite.tier > 0) {
            sprite.rotation = flake.rotation;
        }
        if (sprite.tier >= 2) {
            sprite.tiltX = s_flutterTilt * std::sin(flake.tiltX);
            sprite.tiltY = s_flutterTilt * std::sin(flake.tiltY);
        }
    }
    return sprite;
}

SpriteShape shapeFor(qreal deviceSize, FlakeStyle style)
{
    if (style == FlakeStyle::Realistic) {
        return SpriteShape::Atlas;
    }
    if (style != FlakeStyle::Crystal) {
        return SpriteShape::Blob;
    }
    return deviceSize < s_detailedCrystalSize ? SpriteShape::SmallCrystal : SpriteShape::Crystal;
}

/** A transparent premultiplied image @a extent design units square. */
static QImage sprite(int extent, int supersample)
{
    const int side = extent * std::max(1, supersample);
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    return image;
}

QImage blobSpriteImage(int supersample)
{
    QImage image = sprite(s_blobExtent, supersample);

    const qreal centre = s_blobExtent / 2.0;
    QRadialGradient gradient(centre, centre, centre);
    gradient.setColorAt(0.0, s_blobCore);
    QColor shoulder = s_blobBody;
    shoulder.setAlphaF(s_blobShoulderAlpha);
    gradient.setColorAt(s_blobShoulder, shoulder);
    QColor rim = s_blobBody;
    rim.setAlphaF(0.0);
    gradient.setColorAt(1.0, rim);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    // Everything below is in design units; the supersampling is a scale on the
    // way out, so the prototype's numbers stay the prototype's numbers.
    painter.scale(image.width() / qreal(s_blobExtent), image.height() / qreal(s_blobExtent));
    painter.fillRect(QRectF(0, 0, s_blobExtent, s_blobExtent), gradient);

    return image;
}

static QImage crystalImage(const CrystalShape &shape, int supersample)
{
    QImage image = sprite(s_crystalExtent, supersample);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(image.width() / qreal(s_crystalExtent), image.height() / qreal(s_crystalExtent));
    painter.translate(s_crystalExtent / 2.0, s_crystalExtent / 2.0);

    QPen pen(QColor(255, 255, 255, s_crystalInk));
    pen.setCapStyle(Qt::RoundCap);

    for (int arm = 0; arm < s_crystalArms; ++arm) {
        painter.save();
        painter.rotate(arm * 360.0 / s_crystalArms);

        pen.setWidthF(shape.armWidth);
        painter.setPen(pen);
        painter.drawLine(QPointF(0, 0), QPointF(0, -shape.arm));

        pen.setWidthF(shape.branchWidth);
        painter.setPen(pen);
        for (const qreal along : shape.branches) {
            const QPointF root(0, -along);
            painter.drawLine(root, root + QPointF(shape.branch, -shape.branch));
            painter.drawLine(root, root + QPointF(-shape.branch, -shape.branch));
        }

        painter.restore();
    }

    return image;
}

QImage crystalSpriteImage(int supersample)
{
    return crystalImage(s_detailedCrystal, supersample);
}

QImage smallCrystalSpriteImage(int supersample)
{
    return crystalImage(s_smallCrystal, supersample);
}

QImage spriteImage(SpriteShape shape)
{
    switch (shape) {
    case SpriteShape::Crystal:
        return crystalSpriteImage();
    case SpriteShape::SmallCrystal:
        return smallCrystalSpriteImage();
    case SpriteShape::Atlas:
        return atlasImage();
    case SpriteShape::Blob:
        break;
    }
    return blobSpriteImage();
}

/** How many times @a side can be halved without going below @a coarsest, plus one. */
static int levelsDownTo(int side, int coarsest)
{
    return std::bit_width(unsigned(std::max(1, side / coarsest)));
}

int spriteMipLevels(SpriteShape shape)
{
    switch (shape) {
    case SpriteShape::Crystal:
        return levelsDownTo(s_crystalExtent * s_spriteSupersample, s_detailedCrystalCoarsest);
    case SpriteShape::SmallCrystal:
        return levelsDownTo(s_crystalExtent * s_spriteSupersample, s_smallCrystalCoarsest);
    case SpriteShape::Atlas:
        // Down to 16 texels a cell: coarser levels would reach across the
        // margin into the next design.
        return levelsDownTo(s_atlasCell * s_atlasVariants, s_atlasCell / 8 * s_atlasVariants);
    case SpriteShape::Blob:
        break;
    }
    // All the way down to a single texel: a blob is nothing but falloff, with
    // no stroke in it for a coarse level to blur.
    return levelsDownTo(s_blobExtent * s_spriteSupersample, 1);
}

} // namespace Snow
