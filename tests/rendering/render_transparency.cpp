#include "framework/scene_test_utils.h"
#include "testlib/test_scenes.h"
#include <gtest/gtest.h>

#include <Inventor/SoOffscreenRenderer.h>
#include <Inventor/actions/SoGLRenderAction.h>
#include <Inventor/nodes/SoClipPlane.h>
#include <Inventor/nodes/SoCoordinate3.h>
#include <Inventor/nodes/SoCube.h>
#include <Inventor/nodes/SoDirectionalLight.h>
#include <Inventor/nodes/SoFaceSet.h>
#include <Inventor/nodes/SoFragmentShader.h>
#include <Inventor/nodes/SoMaterial.h>
#include <Inventor/nodes/SoOrthographicCamera.h>
#include <Inventor/nodes/SoRotationXYZ.h>
#include <Inventor/nodes/SoSeparator.h>
#include <Inventor/nodes/SoShaderProgram.h>
#include <Inventor/nodes/SoSphere.h>
#include <Inventor/nodes/SoTexture2.h>
#include <Inventor/nodes/SoTextureCoordinate2.h>
#include <Inventor/nodes/SoTranslation.h>
#include <Inventor/nodes/SoTransparencyType.h>
#include <Obol/cad/CadGeometry.h>
#include <Obol/cad/CadGeometryValidation.h>
#include <Obol/cad/CadIds.h>
#include <Obol/cad/SoCADAssembly.h>
#include <Obol/cad/SoCADViewState.h>

#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>

namespace {

int countVisibleCenter(const ObolTestSupport::RenderFixture & fixture)
{
    constexpr int W = 256;
    constexpr int H = 256;
    constexpr int radius = W / 4;
    int visible = 0;
    const auto & pixels = fixture.pixels();
    for (int y = H / 2 - radius; y <= H / 2 + radius; y += 2) {
        for (int x = W / 2 - radius; x <= W / 2 + radius; x += 2) {
            if (x < 0 || x >= W || y < 0 || y >= H) continue;
            const unsigned char * p = pixels.data() + (y * W + x) * 3;
            if (p[0] > 20 || p[1] > 20 || p[2] > 20) ++visible;
        }
    }
    return visible;
}

SoSeparator * makeColoredQuad(float z, const SbColor & color, float transparency,
                              bool withTexCoords = false)
{
    auto * sep = new SoSeparator;
    auto * mat = new SoMaterial;
    mat->diffuseColor.setValue(color);
    mat->ambientColor.setValue(color);
    mat->emissiveColor.setValue(color * 0.5f);
    mat->transparency.setValue(transparency);
    sep->addChild(mat);

    if (withTexCoords) {
        auto * tc = new SoTextureCoordinate2;
        const SbVec2f uv[4] = {
            SbVec2f(0.0f, 0.0f), SbVec2f(1.0f, 0.0f),
            SbVec2f(1.0f, 1.0f), SbVec2f(0.0f, 1.0f)
        };
        tc->point.setValues(0, 4, uv);
        sep->addChild(tc);
    }

    auto * coords = new SoCoordinate3;
    const SbVec3f pts[4] = {
        SbVec3f(-0.8f, -0.8f, z),
        SbVec3f( 0.8f, -0.8f, z),
        SbVec3f( 0.8f,  0.8f, z),
        SbVec3f(-0.8f,  0.8f, z)
    };
    coords->point.setValues(0, 4, pts);
    sep->addChild(coords);

    auto * fs = new SoFaceSet;
    fs->numVertices.setValue(4);
    sep->addChild(fs);
    return sep;
}

SoSeparator * makeBaseScene(SoOrthographicCamera ** outCam = nullptr)
{
    auto * root = new SoSeparator;
    auto * cam = new SoOrthographicCamera;
    cam->position.setValue(0.0f, 0.0f, 10.0f);
    cam->nearDistance.setValue(1.0f);
    cam->farDistance.setValue(30.0f);
    cam->height.setValue(2.0f);
    root->addChild(cam);
    if (outCam) *outCam = cam;

    auto * light = new SoDirectionalLight;
    light->direction.setValue(0.0f, 0.0f, -1.0f);
    root->addChild(light);
    return root;
}

std::array<unsigned char, 3> renderPixelAt(
    SoSeparator * root,
    SoGLRenderAction::TransparencyType type,
    int px, int py,
    int imageSize = 64)
{
    ObolTestSupport::RenderFixture fixture(imageSize, imageSize);
    EXPECT_TRUE(fixture.available());
    fixture.renderer()->setComponents(SoOffscreenRenderer::RGB);
    fixture.renderer()->setBackgroundColor(SbColor(0.0f, 0.0f, 0.0f));
    fixture.renderer()->getGLRenderAction()->setTransparencyType(type);
    EXPECT_TRUE(fixture.render(root));
    const auto & buf = fixture.pixels();
    const size_t idx = (static_cast<size_t>(py) * imageSize + px) * 3;
    return {buf[idx], buf[idx + 1], buf[idx + 2]};
}

SoCADAssembly * makeTransparentCadQuad(float z, const SbColor4f & color)
{
    auto * assembly = new SoCADAssembly;
    Obol::PartGeometryBuilder builder;
    Obol::TriMesh mesh;
    mesh.positions = {
        SbVec3f(-0.8f, -0.8f, 0.0f),
        SbVec3f( 0.8f, -0.8f, 0.0f),
        SbVec3f( 0.8f,  0.8f, 0.0f),
        SbVec3f(-0.8f,  0.8f, 0.0f),
    };
    mesh.normals = {
        SbVec3f(0.0f, 0.0f, 1.0f),
        SbVec3f(0.0f, 0.0f, 1.0f),
        SbVec3f(0.0f, 0.0f, 1.0f),
        SbVec3f(0.0f, 0.0f, 1.0f),
    };
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.bounds = SbBox3f(SbVec3f(-0.8f, -0.8f, -0.01f),
                          SbVec3f( 0.8f,  0.8f,  0.01f));
    builder.shaded = mesh;
    const auto admitted = Obol::cadAdmitPartGeometry(builder);
    EXPECT_TRUE(admitted);
    const Obol::PartId partId = Obol::CadIdBuilder::partId("wboit-scene-quad");
    EXPECT_TRUE(assembly->upsertParts({{partId, admitted.geometry}}));

    Obol::InstanceRecord rec;
    rec.part = partId;
    rec.localToRoot.setTranslate(SbVec3f(0.0f, 0.0f, z));
    rec.style.useGeometryColor = false;
    rec.style.hasColorOverride = true;
    rec.style.color = color;
    EXPECT_TRUE(assembly->upsertInstances(
        {{Obol::CadIdBuilder::instanceId("wboit-scene-inst"), rec}}));
    return assembly;
}

} // namespace

TEST(RenderSceneFactories, TransparencyScenePreservesVisiblePixels)
{
    ObolTestSupport::RenderFixture fixture(256, 256);
    ASSERT_TRUE(fixture.available());
    auto scene = ObolTestSupport::makeScene(
        ObolTest::Scenes::createTransparency, fixture);
    ASSERT_TRUE(fixture.render(scene.root()));
    EXPECT_GE(countVisibleCenter(fixture), 5);
}

TEST(WeightedBlendedOitTests, StandardShapesOrderIndependentAndDepthWeighted)
{
    const auto runOrder = [](bool reverseOrder) {
        SoSeparator * root = makeBaseScene();
        root->ref();
        if (!reverseOrder) {
            root->addChild(makeColoredQuad(1.0f, SbColor(1.0f, 0.0f, 0.0f), 0.5f));
            root->addChild(makeColoredQuad(-2.0f, SbColor(0.0f, 0.0f, 1.0f), 0.5f));
        } else {
            root->addChild(makeColoredQuad(-2.0f, SbColor(0.0f, 0.0f, 1.0f), 0.5f));
            root->addChild(makeColoredQuad(1.0f, SbColor(1.0f, 0.0f, 0.0f), 0.5f));
        }
        auto px = renderPixelAt(root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 32, 32);
        root->unref();
        return px;
    };

    const auto orderAB = runOrder(false);
    const auto orderBA = runOrder(true);
    EXPECT_NEAR(orderAB[0], orderBA[0], 2);
    EXPECT_NEAR(orderAB[1], orderBA[1], 2);
    EXPECT_NEAR(orderAB[2], orderBA[2], 2);
    EXPECT_GT(orderAB[0], 40);
    EXPECT_GT(orderAB[2], 15);
    EXPECT_GT(orderAB[0], orderAB[2]);
}

TEST(WeightedBlendedOitTests, MixedOpaqueAndTransparentRespectsDepth)
{
    SoSeparator * root = makeBaseScene();
    root->ref();
    root->addChild(makeColoredQuad(1.0f, SbColor(1.0f, 0.0f, 0.0f), 0.5f));
    root->addChild(makeColoredQuad(0.0f, SbColor(0.0f, 1.0f, 0.0f), 0.0f));
    root->addChild(makeColoredQuad(-2.0f, SbColor(0.0f, 0.0f, 1.0f), 0.5f));

    const auto px = renderPixelAt(
        root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 32, 32);
    root->unref();
    EXPECT_GT(px[0], 40);
    EXPECT_GT(px[1], 40);
    EXPECT_LT(px[2], 10);
}

TEST(WeightedBlendedOitTests, TexturedTransparentShapePreservesTexture)
{
    SoSeparator * root = makeBaseScene();
    root->ref();
    auto * tex = new SoTexture2;
    const unsigned char cyan[4 * 4 * 3] = {
        0, 255, 255,  0, 255, 255,  0, 255, 255,  0, 255, 255,
        0, 255, 255,  0, 255, 255,  0, 255, 255,  0, 255, 255,
        0, 255, 255,  0, 255, 255,  0, 255, 255,  0, 255, 255,
        0, 255, 255,  0, 255, 255,  0, 255, 255,  0, 255, 255,
    };
    tex->image.setValue(SbVec2s(4, 4), 3, cyan);
    root->addChild(tex);
    root->addChild(makeColoredQuad(0.0f, SbColor(1.0f, 1.0f, 1.0f), 0.5f, true));

    const auto px = renderPixelAt(
        root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 32, 32);
    root->unref();
    EXPECT_LT(px[0], 15);
    EXPECT_GT(px[1], 60);
    EXPECT_GT(px[2], 60);
}

TEST(WeightedBlendedOitTests, ClipPlaneClipsTransparentGeometry)
{
    SoSeparator * root = makeBaseScene();
    root->ref();
    auto * clip = new SoClipPlane;
    // Keep x <= 0 (normal pointing toward -X).
    clip->plane.setValue(SbPlane(SbVec3f(-1.0f, 0.0f, 0.0f), 0.0f));
    root->addChild(clip);
    root->addChild(makeColoredQuad(0.0f, SbColor(1.0f, 0.0f, 0.0f), 0.5f));

    const auto leftPx = renderPixelAt(
        root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 20, 32);
    const auto rightPx = renderPixelAt(
        root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 44, 32);
    root->unref();
    EXPECT_GT(leftPx[0], 40);
    EXPECT_LT(rightPx[0], 10);
}

TEST(WeightedBlendedOitTests, SoTransparencyTypeNodeSelectsWeightedBlendedOit)
{
    const auto runOrder = [](bool reverseOrder) {
        SoSeparator * root = makeBaseScene();
        root->ref();
        auto * ttype = new SoTransparencyType;
        ttype->value.setValue(SoTransparencyType::WEIGHTED_BLENDED_OIT);
        root->addChild(ttype);
        if (!reverseOrder) {
            root->addChild(makeColoredQuad(1.0f, SbColor(1.0f, 0.0f, 0.0f), 0.5f));
            root->addChild(makeColoredQuad(-2.0f, SbColor(0.0f, 0.0f, 1.0f), 0.5f));
        } else {
            root->addChild(makeColoredQuad(-2.0f, SbColor(0.0f, 0.0f, 1.0f), 0.5f));
            root->addChild(makeColoredQuad(1.0f, SbColor(1.0f, 0.0f, 0.0f), 0.5f));
        }
        // Leave action at default BLEND; SoTransparencyType node selects WBOIT.
        auto px = renderPixelAt(root, SoGLRenderAction::BLEND, 32, 32);
        root->unref();
        return px;
    };

    const auto orderAB = runOrder(false);
    const auto orderBA = runOrder(true);
    EXPECT_NEAR(orderAB[0], orderBA[0], 2);
    EXPECT_NEAR(orderAB[2], orderBA[2], 2);
    EXPECT_GT(orderAB[0], orderAB[2]);
}

TEST(WeightedBlendedOitTests, MixedCadAssemblyAndStandardShapesShareOitPass)
{
    SoCADAssembly::initClass();
    const auto runOrder = [](bool cadFirst) {
        SoSeparator * root = makeBaseScene();
        root->ref();
        auto * view = new SoCADViewState;
        view->drawMode = SoCADViewState::SHADED;
        root->addChild(view);
        if (cadFirst) {
            root->addChild(makeTransparentCadQuad(1.0f, SbColor4f(1.0f, 0.0f, 0.0f, 0.5f)));
            root->addChild(makeColoredQuad(-2.0f, SbColor(0.0f, 0.0f, 1.0f), 0.5f));
        } else {
            root->addChild(makeColoredQuad(-2.0f, SbColor(0.0f, 0.0f, 1.0f), 0.5f));
            root->addChild(makeTransparentCadQuad(1.0f, SbColor4f(1.0f, 0.0f, 0.0f, 0.5f)));
        }
        auto px = renderPixelAt(root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 32, 32);
        root->unref();
        return px;
    };

    const auto cadFirstPx = runOrder(true);
    const auto shapeFirstPx = runOrder(false);
    EXPECT_NEAR(cadFirstPx[0], shapeFirstPx[0], 3);
    EXPECT_NEAR(cadFirstPx[2], shapeFirstPx[2], 3);
    EXPECT_GT(cadFirstPx[0], 40);
    EXPECT_GT(cadFirstPx[2], 15);
    EXPECT_GT(cadFirstPx[0], cadFirstPx[2]);
}

TEST(WeightedBlendedOitTests, CustomShaderProgramCoexistsWithoutCorruption)
{
    SoSeparator * root = makeBaseScene();
    root->ref();
    root->addChild(makeColoredQuad(-1.0f, SbColor(0.0f, 0.0f, 1.0f), 0.5f));

    auto * customSep = new SoSeparator;
    auto * prog = new SoShaderProgram;
    auto * frag = new SoFragmentShader;
    frag->sourceType.setValue(SoShaderObject::GLSL_PROGRAM);
    frag->sourceProgram.setValue(
        "void main() { gl_FragColor = vec4(1.0, 1.0, 0.0, 0.5); }\n");
    prog->shaderObject.set1Value(0, frag);
    customSep->addChild(prog);
    customSep->addChild(makeColoredQuad(1.0f, SbColor(1.0f, 1.0f, 0.0f), 0.5f));
    root->addChild(customSep);

    const auto px = renderPixelAt(
        root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 32, 32);
    root->unref();
    // Both the WBOIT blue quad and the deferred custom-shader yellow quad contribute.
    EXPECT_GT(px[0], 60);
    EXPECT_GT(px[1], 60);
    EXPECT_GT(px[2], 20);
}

TEST(WeightedBlendedOitTests, SingleLayerMatchesExactAlphaOver)
{
    // A single translucent layer (C, alpha) over opaque background B must match
    // standard alpha blending C*alpha + B*(1-alpha) because the depth weight
    // cancels out in (C*alpha*w)/(alpha*w).
    SoSeparator * root = makeBaseScene();
    root->ref();
    root->addChild(makeColoredQuad(0.0f, SbColor(1.0f, 0.25f, 0.0f), 0.4f));

    const auto renderWithBg = [&](SoGLRenderAction::TransparencyType type) {
        ObolTestSupport::RenderFixture fixture(64, 64);
        EXPECT_TRUE(fixture.available());
        fixture.renderer()->setComponents(SoOffscreenRenderer::RGB);
        fixture.renderer()->setBackgroundColor(SbColor(0.2f, 0.4f, 0.8f));
        fixture.renderer()->getGLRenderAction()->setTransparencyType(type);
        EXPECT_TRUE(fixture.render(root));
        const auto & buf = fixture.pixels();
        const size_t idx = (32u * 64u + 32u) * 3u;
        return std::array<unsigned char, 3>{buf[idx], buf[idx + 1], buf[idx + 2]};
    };

    const auto blendPx = renderWithBg(SoGLRenderAction::DELAYED_BLEND);
    const auto oitPx = renderWithBg(SoGLRenderAction::WEIGHTED_BLENDED_OIT);
    root->unref();

    EXPECT_NEAR(oitPx[0], blendPx[0], 4);
    EXPECT_NEAR(oitPx[1], blendPx[1], 4);
    EXPECT_NEAR(oitPx[2], blendPx[2], 4);
}

TEST(WeightedBlendedOitTests, IntersectingPlanesAreOrderIndependentWithoutSeam)
{
    // Classic X-planes OIT torture test: two intersecting tilted translucent
    // quads where per-object sorting always produces a hard seam.
    const auto makeTiltedPlane = [](float angleRad, const SbColor & color) {
        auto * sep = new SoSeparator;
        auto * rot = new SoRotationXYZ;
        rot->axis.setValue(SoRotationXYZ::Y);
        rot->angle.setValue(angleRad);
        sep->addChild(rot);
        sep->addChild(makeColoredQuad(0.0f, color, 0.5f));
        return sep;
    };

    const auto renderBuffer = [&](bool reverseOrder) {
        SoSeparator * root = makeBaseScene();
        root->ref();
        // Plane A (+0.6 rad around Y): right side (+X) is closer (+Z), left (-X) is farther (-Z).
        // Plane B (-0.6 rad around Y): left side (-X) is closer (+Z), right (+X) is farther (-Z).
        if (!reverseOrder) {
            root->addChild(makeTiltedPlane( 0.6f, SbColor(1.0f, 0.0f, 0.0f)));
            root->addChild(makeTiltedPlane(-0.6f, SbColor(0.0f, 0.0f, 1.0f)));
        } else {
            root->addChild(makeTiltedPlane(-0.6f, SbColor(0.0f, 0.0f, 1.0f)));
            root->addChild(makeTiltedPlane( 0.6f, SbColor(1.0f, 0.0f, 0.0f)));
        }
        ObolTestSupport::RenderFixture fixture(64, 64);
        EXPECT_TRUE(fixture.available());
        fixture.renderer()->setComponents(SoOffscreenRenderer::RGB);
        fixture.renderer()->setBackgroundColor(SbColor(0.0f, 0.0f, 0.0f));
        fixture.renderer()->getGLRenderAction()->setTransparencyType(
            SoGLRenderAction::WEIGHTED_BLENDED_OIT);
        EXPECT_TRUE(fixture.render(root));
        auto pixels = fixture.pixels();
        root->unref();
        return pixels;
    };

    const auto bufAB = renderBuffer(false);
    const auto bufBA = renderBuffer(true);
    ASSERT_EQ(bufAB.size(), bufBA.size());

    // Entire image must be order-independent across both sides of the intersection.
    int maxDiff = 0;
    for (size_t i = 0; i < bufAB.size(); ++i) {
        const int diff = std::abs(int(bufAB[i]) - int(bufBA[i]));
        if (diff > maxDiff) maxDiff = diff;
    }
    EXPECT_LE(maxDiff, 3);

    // Sample left (x=22) and right (x=42) of the intersection line (x=32).
    // Rotating around +Y by +0.6 moves -X toward +Z (closer) and +X toward -Z.
    const size_t leftIdx = (32u * 64u + 22u) * 3u;
    const size_t rightIdx = (32u * 64u + 42u) * 3u;
    // Left side: red plane (+0.6 rad) is in front -> red > blue; both visible.
    EXPECT_GT(bufAB[leftIdx], bufAB[leftIdx + 2]);
    EXPECT_GT(bufAB[leftIdx + 2], 15);
    // Right side: blue plane (-0.6 rad) is in front -> blue > red; both visible.
    EXPECT_GT(bufAB[rightIdx + 2], bufAB[rightIdx]);
    EXPECT_GT(bufAB[rightIdx], 15);
}

TEST(WeightedBlendedOitTests, ZeroAlphaAndHighAlphaBoundaries)
{
    // A fully transparent (alpha=0) quad in front of an opaque green quad must
    // leave the pixel unchanged (no 0/0 NaN or black artifact).
    {
        SoSeparator * root = makeBaseScene();
        root->ref();
        root->addChild(makeColoredQuad(1.0f, SbColor(1.0f, 0.0f, 0.0f), 1.0f));
        root->addChild(makeColoredQuad(0.0f, SbColor(0.0f, 1.0f, 0.0f), 0.0f));

        const auto oitPx = renderPixelAt(
            root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 32, 32);
        const auto opaqueOnly = [&]() {
            SoSeparator * refRoot = makeBaseScene();
            refRoot->ref();
            refRoot->addChild(makeColoredQuad(0.0f, SbColor(0.0f, 1.0f, 0.0f), 0.0f));
            auto p = renderPixelAt(refRoot, SoGLRenderAction::DELAYED_BLEND, 32, 32);
            refRoot->unref();
            return p;
        }();
        root->unref();

        EXPECT_NEAR(oitPx[0], opaqueOnly[0], 2);
        EXPECT_NEAR(oitPx[1], opaqueOnly[1], 2);
        EXPECT_NEAR(oitPx[2], opaqueOnly[2], 2);
    }

    // High-opacity front red (alpha=0.95) over faint back blue (alpha=0.1)
    // must strongly favor red.
    {
        SoSeparator * root = makeBaseScene();
        root->ref();
        root->addChild(makeColoredQuad(1.0f, SbColor(1.0f, 0.0f, 0.0f), 0.05f));
        root->addChild(makeColoredQuad(-1.0f, SbColor(0.0f, 0.0f, 1.0f), 0.90f));
        const auto px = renderPixelAt(
            root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 32, 32);
        root->unref();

        EXPECT_GT(px[0], 120);
        EXPECT_LT(px[2], 15);
    }
}

TEST(WeightedBlendedOitTests, DeepStackTwelveLayersNoOverflowAndOrderIndependent)
{
    // 12 overlapping translucent layers (alpha=0.2 each): verifies RGBA16F
    // accumulation does not overflow to Inf/NaN and remains order-independent
    // across front-to-back, back-to-front, and interleaved orderings.
    constexpr int kLayers = 12;
    const auto renderOrder = [](const std::array<int, kLayers> & order) {
        SoSeparator * root = makeBaseScene();
        root->ref();
        for (int idx : order) {
            const float z = 3.0f - static_cast<float>(idx) * 0.5f;
            const SbColor col = (idx % 2 == 0)
                ? SbColor(1.0f, 0.2f, 0.1f)
                : SbColor(0.1f, 0.4f, 1.0f);
            root->addChild(makeColoredQuad(z, col, 0.8f));
        }
        auto px = renderPixelAt(
            root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 32, 32);
        root->unref();
        return px;
    };

    const std::array<int, kLayers> frontToBack =
        {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    const std::array<int, kLayers> backToFront =
        {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};
    const std::array<int, kLayers> interleaved =
        {5, 0, 11, 2, 9, 4, 7, 6, 3, 8, 1, 10};

    const auto pxFTB = renderOrder(frontToBack);
    const auto pxBTF = renderOrder(backToFront);
    const auto pxMix = renderOrder(interleaved);

    for (size_t c = 0; c < 3; ++c) {
        EXPECT_NEAR(pxFTB[c], pxBTF[c], 3);
        EXPECT_NEAR(pxFTB[c], pxMix[c], 3);
    }
    // Both red and blue channels must be cleanly non-zero (no NaN/Inf dropout).
    EXPECT_GT(pxFTB[0], 50);
    EXPECT_GT(pxFTB[2], 40);
}

TEST(WeightedBlendedOitTests, NestedConcentricShellsAroundOpaqueCore)
{
    // CAD enclosure case: an opaque green core inside two translucent concentric
    // shells (outer red, inner blue).  Verifies the opaque core is visible
    // through the front shell faces, shell back faces behind the core are
    // depth-culled, and shell submission order does not alter the result.
    const auto makeShell = [](float size, const SbColor & color, float transp) {
        auto * sep = new SoSeparator;
        auto * mat = new SoMaterial;
        mat->diffuseColor.setValue(color);
        mat->ambientColor.setValue(color);
        mat->emissiveColor.setValue(color * 0.4f);
        mat->transparency.setValue(transp);
        sep->addChild(mat);
        auto * cube = new SoCube;
        cube->width.setValue(size);
        cube->height.setValue(size);
        cube->depth.setValue(size);
        sep->addChild(cube);
        return sep;
    };

    const auto renderShells = [&](bool outerFirst, bool includeOpaqueCore) {
        SoSeparator * root = makeBaseScene();
        root->ref();
        if (includeOpaqueCore) {
            root->addChild(makeShell(0.5f, SbColor(0.0f, 1.0f, 0.0f), 0.0f));
        }
        if (outerFirst) {
            root->addChild(makeShell(1.4f, SbColor(1.0f, 0.0f, 0.0f), 0.7f));
            root->addChild(makeShell(1.0f, SbColor(0.0f, 0.0f, 1.0f), 0.7f));
        } else {
            root->addChild(makeShell(1.0f, SbColor(0.0f, 0.0f, 1.0f), 0.7f));
            root->addChild(makeShell(1.4f, SbColor(1.0f, 0.0f, 0.0f), 0.7f));
        }
        auto px = renderPixelAt(
            root, SoGLRenderAction::WEIGHTED_BLENDED_OIT, 32, 32);
        root->unref();
        return px;
    };

    const auto outerFirstPx = renderShells(true, true);
    const auto innerFirstPx = renderShells(false, true);
    const auto noCorePx = renderShells(true, false);

    // Order-independent with opaque core present.
    for (size_t c = 0; c < 3; ++c) {
        EXPECT_NEAR(outerFirstPx[c], innerFirstPx[c], 3);
    }
    // Opaque green core is clearly visible at the center through both shells.
    EXPECT_GT(outerFirstPx[1], 50);
    EXPECT_LT(noCorePx[1], 10);
    // Front red and blue shells both contribute over the core.
    EXPECT_GT(outerFirstPx[0], 25);
    EXPECT_GT(outerFirstPx[2], 10);
}

TEST(WeightedBlendedOitTests, ColoredBackgroundPreservedOutsideGeometry)
{
    // Uncovered pixels on a non-black background must remain bit-for-bit
    // identical (composite pass discards reveal >= 0.9999 without tinting).
    SoSeparator * root = makeBaseScene();
    root->ref();
    // Small centered quad covering only the middle of the 64x64 viewport.
    auto * sep = new SoSeparator;
    auto * mat = new SoMaterial;
    mat->diffuseColor.setValue(1.0f, 0.0f, 0.0f);
    mat->emissiveColor.setValue(0.5f, 0.0f, 0.0f);
    mat->transparency.setValue(0.5f);
    sep->addChild(mat);
    auto * coords = new SoCoordinate3;
    const SbVec3f pts[4] = {
        SbVec3f(-0.25f, -0.25f, 0.0f),
        SbVec3f( 0.25f, -0.25f, 0.0f),
        SbVec3f( 0.25f,  0.25f, 0.0f),
        SbVec3f(-0.25f,  0.25f, 0.0f)
    };
    coords->point.setValues(0, 4, pts);
    sep->addChild(coords);
    auto * fs = new SoFaceSet;
    fs->numVertices.setValue(4);
    sep->addChild(fs);
    root->addChild(sep);

    ObolTestSupport::RenderFixture fixture(64, 64);
    ASSERT_TRUE(fixture.available());
    fixture.renderer()->setComponents(SoOffscreenRenderer::RGB);
    fixture.renderer()->setBackgroundColor(SbColor(0.2f, 0.5f, 0.8f));
    fixture.renderer()->getGLRenderAction()->setTransparencyType(
        SoGLRenderAction::WEIGHTED_BLENDED_OIT);
    ASSERT_TRUE(fixture.renderer()->render(root));
    const unsigned char * buf = fixture.renderer()->getBuffer();
    ASSERT_NE(buf, nullptr);
    root->unref();

    // Corner pixel (4, 4) is uncovered -> must match background (51, 128, 204).
    const size_t bgIdx = (4u * 64u + 4u) * 3u;
    EXPECT_NEAR(buf[bgIdx + 0], 51, 2);
    EXPECT_NEAR(buf[bgIdx + 1], 128, 2);
    EXPECT_NEAR(buf[bgIdx + 2], 204, 2);

    // Center pixel (32, 32) is covered -> red increased, green/blue attenuated.
    const size_t fgIdx = (32u * 64u + 32u) * 3u;
    EXPECT_GT(buf[fgIdx + 0], buf[bgIdx + 0] + 40);
    EXPECT_LT(buf[fgIdx + 2], buf[bgIdx + 2] - 40);
}

TEST(WeightedBlendedOitTests, ViewportResizeReallocatesTargetsCleanly)
{
    // Reusing the same offscreen renderer / GL context across a viewport resize
    // must reallocate WBOIT FBO attachments without cropping or stale state.
    SoSeparator * root = makeBaseScene();
    root->ref();
    root->addChild(makeColoredQuad(1.0f, SbColor(1.0f, 0.0f, 0.0f), 0.5f));
    root->addChild(makeColoredQuad(-2.0f, SbColor(0.0f, 0.0f, 1.0f), 0.5f));

    ObolTestSupport::RenderFixture fixture(64, 64);
    ASSERT_TRUE(fixture.available());
    fixture.renderer()->setComponents(SoOffscreenRenderer::RGB);
    fixture.renderer()->setBackgroundColor(SbColor(0.0f, 0.0f, 0.0f));
    fixture.renderer()->getGLRenderAction()->setTransparencyType(
        SoGLRenderAction::WEIGHTED_BLENDED_OIT);
    ASSERT_TRUE(fixture.render(root));

    // Resize to a larger non-square viewport on the same renderer/context.
    fixture.renderer()->setViewportRegion(SbViewportRegion(128, 96));
    ASSERT_TRUE(fixture.renderer()->render(root));
    const unsigned char * buf = fixture.renderer()->getBuffer();
    ASSERT_NE(buf, nullptr);
    const size_t centerIdx = (48u * 128u + 64u) * 3u;
    EXPECT_GT(buf[centerIdx + 0], 40);
    EXPECT_GT(buf[centerIdx + 2], 15);
    EXPECT_GT(buf[centerIdx + 0], buf[centerIdx + 2]);
    root->unref();
}
