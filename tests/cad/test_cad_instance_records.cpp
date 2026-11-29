/**
 * @file test_cad_instance_records.cpp
 * @brief Lossless SoCADAssembly instance-record tests.
 */

/* Qt defines emit as an empty macro.  Parse the public geometry header
 * under that condition so callback parameter names remain macro-safe. */
#define emit
#include <Obol/cad/CadGeometry.h>
#undef emit
#include <Obol/cad/SoCADAssembly.h>
#include <Obol/cad/CadViewState.h>
#include "CadGpuResources.h"
#include "CadIdentityCounter.h"
#include "CadSceneMutationTestHooks.h"

#include <gtest/gtest.h>

#include <Inventor/SoDB.h>
#include <Inventor/actions/SoGetBoundingBoxAction.h>
#include <Inventor/actions/SoRayPickAction.h>
#include <Inventor/nodes/SoSeparator.h>
#include <Inventor/nodes/SoOrthographicCamera.h>
#include <Inventor/nodes/SoPerspectiveCamera.h>
#include <Obol/cad/SoCADViewState.h>
#include <Inventor/sensors/SoNodeSensor.h>

#include <atomic>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <type_traits>

static_assert(std::is_default_constructible<Obol::PartGeometryBuilder>::value,
    "CAD producers need a mutable geometry builder");
static_assert(!std::is_default_constructible<Obol::PartGeometry>::value,
    "renderer-visible geometry must enter through admission");
static_assert(!std::is_copy_constructible<Obol::PartGeometry>::value,
    "admitted geometry snapshots must not regain mutable aliases");

namespace {

TEST(CadGpuCacheCredentials, RetainAllAuthoritativeInputsExactly)
{
    Obol::internal::CadFlatRangeKey flat;
    flat.instance = Obol::CadIdBuilder::instanceId("flat-cache-instance");
    flat.part = Obol::CadIdBuilder::partId("flat-cache-part");
    flat.cut = 3;
    flat.sourceRevision = 17;
    flat.transform[0] = 1.0f;
    flat.transform[5] = 1.0f;
    flat.transform[10] = 1.0f;
    flat.transform[15] = 1.0f;
    flat.sourceFirst = 9;
    flat.sourceCount = 12;
    EXPECT_EQ(flat, flat);

    Obol::internal::CadFlatRangeKey changedFlat = flat;
    changedFlat.transform[12] = 2.0f;
    EXPECT_FALSE(flat == changedFlat);
    changedFlat = flat;
    ++changedFlat.sourceFirst;
    EXPECT_FALSE(flat == changedFlat);

    Obol::internal::CadSubpixelProxyStamp proxy;
    proxy.sourceRevision = 5;
    proxy.attributeRevision = 6;
    proxy.presentationRevision = 7;
    proxy.drawMode = Obol::CadDrawMode::Shaded;
    proxy.softwarePresentation = true;
    Obol::internal::CadSubpixelProxyStamp changedProxy = proxy;
    ++changedProxy.attributeRevision;
    EXPECT_NE(proxy, changedProxy);

    Obol::internal::CadProgressiveGpu::CacheKey progressive;
    progressive.representation =
        Obol::internal::CadProgressiveGpu::Representation::TriangleIndexed;
    progressive.progressiveLineage = 23;
    progressive.sourceFirst = 11;
    progressive.sourceCount = 13;
    progressive.quantization = {4, 5, 6};
    Obol::internal::CadProgressiveGpu::CacheKey changedProgressive =
        progressive;
    ++changedProgressive.quantization.zBits;
    EXPECT_NE(progressive, changedProgressive);

    const std::vector<Obol::internal::CadProgressiveGpu::PackedRange>
        ranges = {{1, 2, 3}};
    const std::vector<Obol::internal::CadProgressiveGpu::PackedRange>
        changedRanges = {{1, 2, 4}};
    EXPECT_NE(ranges, changedRanges);
}

TEST(CadIdentityCounter, RejectsReuseAtTheRepresentationBoundary)
{
    uint64_t successor = 17;
    EXPECT_TRUE(Obol::internal::cadIdentitySuccessor(
        UINT64_C(0), successor));
    EXPECT_EQ(successor, UINT64_C(1));
    EXPECT_TRUE(Obol::internal::cadIdentitySuccessor(
        UINT64_MAX - UINT64_C(1), successor));
    EXPECT_EQ(successor, UINT64_MAX);
    EXPECT_FALSE(Obol::internal::cadIdentitySuccessor(
        UINT64_MAX, successor));
    EXPECT_EQ(successor, UINT64_MAX);

    uint64_t nextIdentity = 1;
    EXPECT_EQ(Obol::internal::cadTakeNonzeroIdentity(nextIdentity),
        UINT64_C(1));
    EXPECT_EQ(nextIdentity, UINT64_C(2));

    nextIdentity = UINT64_MAX - UINT64_C(1);
    EXPECT_EQ(Obol::internal::cadTakeNonzeroIdentity(nextIdentity),
        UINT64_MAX - UINT64_C(1));
    EXPECT_EQ(nextIdentity, UINT64_MAX);

    std::atomic<uint64_t> nextAtomicIdentity{41};
    EXPECT_EQ(Obol::internal::cadAtomicTakeNonzeroIdentity(
        nextAtomicIdentity), UINT64_C(41));
    EXPECT_EQ(nextAtomicIdentity.load(std::memory_order_relaxed),
        UINT64_C(42));
}

TEST(CadAssemblyIdentity, IsNonzeroAndDistinctAcrossNodes)
{
    SoCADAssembly::initClass();
    SoCADAssembly *first = new SoCADAssembly;
    SoCADAssembly *second = new SoCADAssembly;
    first->ref();
    second->ref();

    EXPECT_NE(first->assemblyIdentity(), UINT64_C(0));
    EXPECT_NE(second->assemblyIdentity(), UINT64_C(0));
    EXPECT_NE(first->assemblyIdentity(), second->assemblyIdentity());

    first->unref();
    second->unref();
}

static void
nodeChanged(void *data, SoSensor *)
{
    unsigned int *changeCount = static_cast<unsigned int *>(data);
    ++(*changeCount);
}

TEST(CadInstanceRecords, AdmissionCopiesLvalueBuildersIntoImmutableStorage)
{
    Obol::PartGeometryBuilder builder;
    builder.shaded.emplace();
    builder.shaded->positions = {
        SbVec3f(0.0f, 0.0f, 0.0f),
        SbVec3f(1.0f, 0.0f, 0.0f),
        SbVec3f(0.0f, 1.0f, 0.0f)
    };
    builder.shaded->indices = {0, 1, 2};
    builder.shaded->bounds = SbBox3f(
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(1.0f, 1.0f, 0.0f));

    const Obol::CadGeometryAdmission admitted =
        Obol::cadAdmitPartGeometry(builder);
    ASSERT_TRUE(admitted);
    builder.shaded->positions.front() = SbVec3f(9.0f, 9.0f, 9.0f);
    builder.shaded->indices.front() = 2;

    ASSERT_TRUE(admitted.geometry.shared()->shaded.has_value());
    EXPECT_EQ(admitted.geometry.shared()->shaded->positions.front(),
        SbVec3f(0.0f, 0.0f, 0.0f));
    EXPECT_EQ(admitted.geometry.shared()->shaded->indices.front(), 0u);
}

TEST(CadInstanceRecords, GeometrySnapshotOutlivesPartLibraryEntry)
{
    SoCADAssembly::initClass();
    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();
    const Obol::PartId part =
        Obol::CadIdBuilder::partId("owned-query-part");

    Obol::ValidatedPartGeometry snapshot;
    const Obol::PartGeometry *address = nullptr;
    {
        Obol::PartGeometryBuilder builder;
        builder.conservativeBounds = SbBox3f(
            SbVec3f(-2.0f, -1.0f, -0.5f),
            SbVec3f(2.0f, 1.0f, 0.5f));
        const Obol::CadGeometryAdmission admitted =
            Obol::cadAdmitPartGeometry(std::move(builder));
        ASSERT_TRUE(admitted);
        address = admitted.geometry.get();
        ASSERT_TRUE(assembly->upsertParts(
            {{part, admitted.geometry, false}}));
        snapshot = assembly->partGeometrySnapshot(part);
    }

    ASSERT_TRUE(snapshot);
    EXPECT_EQ(snapshot.get(), address);
    assembly->removePart(part);
    EXPECT_FALSE(assembly->partGeometrySnapshot(part));
    EXPECT_EQ(snapshot.get(), address);

    const Obol::InstanceId missing =
        Obol::CadIdBuilder::instanceId("owned-query-missing-instance");
    EXPECT_FALSE(assembly->instanceRecord(missing).has_value());
    EXPECT_FALSE(assembly->getInstanceRecord(missing).has_value());
    assembly->unref();
}

TEST(CadInstanceRecords, ProgressiveClusterRangesRequireTheirActivationData)
{
    Obol::PartGeometryBuilder triangles;
    triangles.shaded.emplace();
    Obol::TriMesh& mesh = *triangles.shaded;
    mesh.positions = {
        SbVec3f(0.0f, 0.0f, 0.0f),
        SbVec3f(1.0f, 0.0f, 0.0f),
        SbVec3f(0.0f, 1.0f, 0.0f),
        SbVec3f(2.0f, 0.0f, 0.0f),
        SbVec3f(3.0f, 0.0f, 0.0f),
        SbVec3f(2.0f, 1.0f, 0.0f)};
    mesh.indices = {0, 1, 2, 3, 4, 5};
    mesh.bounds = SbBox3f(
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(3.0f, 1.0f, 0.0f));
    mesh.progressiveCuts.resize(2);
    mesh.progressiveCuts[0].indexCount = 3;
    mesh.progressiveCuts[0].positionCount = 3;
    mesh.progressiveCuts[1].indexCount = 6;
    mesh.progressiveCuts[1].positionCount = 6;
    mesh.progressiveMinimumCut = 0;
    mesh.progressiveResidentCut = 1;
    mesh.progressiveClusters.resize(1);
    mesh.progressiveClusters[0].bounds = mesh.bounds;
    mesh.progressiveClusters[0].residentCut = 1;
    mesh.progressiveClusters[0].ranges.push_back({3, 3, 0});
    Obol::CadGeometryValidation result =
        Obol::cadValidatePartGeometry(triangles);
    EXPECT_EQ(result.error, Obol::CadGeometryError::InvalidClusterRange);

    mesh.progressiveClusters[0].ranges[0].activationCut = 1;
    EXPECT_TRUE(Obol::cadValidatePartGeometry(triangles));
    mesh.progressiveClusters[0].residentCut =
        Obol::ProgressiveCutUnspecified;
    EXPECT_TRUE(Obol::cadValidatePartGeometry(triangles));

    Obol::PartGeometryBuilder wires;
    wires.wire.emplace();
    Obol::WireRep& wire = *wires.wire;
    wire.segmentPoints = {
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(1.0f, 0.0f, 0.0f),
        SbVec3f(2.0f, 0.0f, 0.0f), SbVec3f(3.0f, 0.0f, 0.0f)};
    wire.bounds = SbBox3f(
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(3.0f, 0.0f, 0.0f));
    wire.progressiveCuts.resize(2);
    wire.progressiveCuts[0].segmentCount = 1;
    wire.progressiveCuts[1].segmentCount = 2;
    wire.progressiveMinimumCut = 0;
    wire.progressiveResidentCut = 1;
    wire.progressiveClusters.resize(1);
    wire.progressiveClusters[0].bounds = wire.bounds;
    wire.progressiveClusters[0].residentCut = 1;
    wire.progressiveClusters[0].ranges.push_back({1, 1, 0});
    result = Obol::cadValidatePartGeometry(wires);
    EXPECT_EQ(result.error, Obol::CadGeometryError::InvalidClusterRange);

    wire.progressiveClusters[0].ranges[0].activationCut = 1;
    EXPECT_TRUE(Obol::cadValidatePartGeometry(wires));
    wire.progressiveClusters[0].residentCut =
        Obol::ProgressiveCutUnspecified;
    EXPECT_TRUE(Obol::cadValidatePartGeometry(wires));
}

TEST(CadInstanceRecords, ProgressiveSpatialMetadataMustBeConservative)
{
    Obol::PartGeometryBuilder triangles;
    triangles.shaded.emplace();
    Obol::TriMesh& mesh = *triangles.shaded;
    mesh.positions = {
        SbVec3f(0.0f, 0.0f, 0.0f),
        SbVec3f(1.0f, 0.0f, 0.0f),
        SbVec3f(0.0f, 1.0f, 0.0f)};
    mesh.indices = {0, 1, 2};
    mesh.bounds = SbBox3f(
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(1.0f, 1.0f, 0.0f));
    mesh.progressiveCuts.resize(1);
    mesh.progressiveCuts[0].indexCount = 3;
    mesh.progressiveCuts[0].positionCount = 3;
    mesh.progressiveCuts[0].quantization = {8, 0, 0};
    mesh.progressiveMinimumCut = 0;
    mesh.progressiveResidentCut = 0;
    mesh.progressiveQuantizationMinimum = SbVec3f(0.0f, 0.0f, 0.0f);
    mesh.progressiveQuantizationMaximum = SbVec3f(0.5f, 1.0f, 0.0f);
    Obol::CadGeometryValidation result =
        Obol::cadValidatePartGeometry(triangles);
    EXPECT_EQ(result.error, Obol::CadGeometryError::NonConservativeBounds);

    mesh.progressiveQuantizationMaximum[0] = 1.0f;
    mesh.progressiveClusters.resize(1);
    mesh.progressiveClusters[0].bounds = SbBox3f(
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(0.5f, 1.0f, 0.0f));
    mesh.progressiveClusters[0].residentCut = 0;
    mesh.progressiveClusters[0].ranges.push_back({0, 3, 0});
    result = Obol::cadValidatePartGeometry(triangles);
    EXPECT_EQ(result.error, Obol::CadGeometryError::NonConservativeBounds);

    mesh.progressiveClusters[0].bounds = mesh.bounds;
    EXPECT_TRUE(Obol::cadValidatePartGeometry(triangles));

    Obol::PartGeometryBuilder wires;
    wires.wire.emplace();
    Obol::WireRep& wire = *wires.wire;
    wire.segmentPoints = {
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(2.0f, 0.0f, 0.0f)};
    wire.bounds = SbBox3f(
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(2.0f, 0.0f, 0.0f));
    wire.progressiveCuts.resize(1);
    wire.progressiveCuts[0].segmentCount = 1;
    wire.progressiveCuts[0].quantization = {8, 0, 0};
    wire.progressiveMinimumCut = 0;
    wire.progressiveResidentCut = 0;
    wire.progressiveQuantizationMinimum = SbVec3f(0.0f, 0.0f, 0.0f);
    wire.progressiveQuantizationMaximum = SbVec3f(2.0f, 0.0f, 0.0f);
    wire.progressiveClusters.resize(1);
    wire.progressiveClusters[0].bounds = SbBox3f(
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(1.0f, 0.0f, 0.0f));
    wire.progressiveClusters[0].residentCut = 0;
    wire.progressiveClusters[0].ranges.push_back({0, 1, 0});
    result = Obol::cadValidatePartGeometry(wires);
    EXPECT_EQ(result.error, Obol::CadGeometryError::NonConservativeBounds);

    wire.progressiveClusters[0].bounds = wire.bounds;
    EXPECT_TRUE(Obol::cadValidatePartGeometry(wires));
}

static bool
sameMatrix(const SbMatrix &a, const SbMatrix &b)
{
    return a == b;
}

static bool
sameRecord(const Obol::InstanceRecord &a, const Obol::InstanceRecord &b)
{
    return a.part == b.part && sameMatrix(a.localToRoot, b.localToRoot) &&
        a.parent == b.parent && a.childName == b.childName &&
        a.occurrenceIndex == b.occurrenceIndex && a.boolOp == b.boolOp &&
        a.style.hasColorOverride == b.style.hasColorOverride &&
        a.style.color == b.style.color && a.style.lineWidth == b.style.lineWidth;
}

static Obol::CadGeometryValidation
admitAndUpsertPart(SoCADAssembly *assembly, Obol::PartId part,
    Obol::PartGeometryBuilder geometry)
{
    const Obol::CadGeometryAdmission admission =
        Obol::cadAdmitPartGeometry(std::move(geometry));
    if (!admission)
        return admission.validation;
    return assembly->upsertParts({{part, admission.geometry}});
}

TEST(CadInstanceRecords, PreserveIdentityGeometryAndBoundsContracts)
{
    SoCADAssembly::initClass();

    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();

    Obol::InstanceRecord first;
    first.part = Obol::CadIdBuilder::partId("shared-part");
    first.parent = Obol::CadIdBuilder::instanceId("parent");
    first.childName = "wheel";
    first.occurrenceIndex = 0;
    first.boolOp = 0;
    first.style.hasColorOverride = true;
    first.style.color = SbColor4f(0.1f, 0.2f, 0.3f, 0.4f);
    first.style.lineWidth = 2.5f;
    first.localToRoot.setTranslate(SbVec3f(1.0f, 2.0f, 3.0f));

    const Obol::CadInstanceUpdateResult firstInsert =
        assembly->upsertInstanceAuto(first);
    ASSERT_TRUE(firstInsert);
    const Obol::InstanceId firstId = firstInsert.instance;
    std::optional<Obol::InstanceRecord> stored =
        assembly->getInstanceRecord(firstId);
    ASSERT_TRUE(stored.has_value());
    EXPECT_TRUE(sameRecord(*stored, first));

    Obol::InstanceRecord duplicate = first;
    duplicate.occurrenceIndex = 1;
    const Obol::CadInstanceUpdateResult duplicateInsert =
        assembly->upsertInstanceAuto(duplicate);
    ASSERT_TRUE(duplicateInsert);
    const Obol::InstanceId duplicateId = duplicateInsert.instance;
    stored = assembly->getInstanceRecord(duplicateId);
    ASSERT_TRUE(stored.has_value());
    EXPECT_NE(duplicateId, firstId);
    EXPECT_TRUE(sameRecord(*stored, duplicate));

    Obol::InstanceRecord subtract = first;
    subtract.boolOp = 1;
    const Obol::CadInstanceUpdateResult subtractInsert =
        assembly->upsertInstanceAuto(subtract);
    ASSERT_TRUE(subtractInsert);
    const Obol::InstanceId subtractId = subtractInsert.instance;
    stored = assembly->getInstanceRecord(subtractId);
    ASSERT_TRUE(stored.has_value());
    EXPECT_NE(subtractId, firstId);
    EXPECT_TRUE(sameRecord(*stored, subtract));

    SbMatrix moved;
    moved.setTranslate(SbVec3f(4.0f, 5.0f, 6.0f));
    ASSERT_TRUE(assembly->updateInstanceTransform(duplicateId, moved));
    stored = assembly->getInstanceRecord(duplicateId);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored->parent, duplicate.parent);
    EXPECT_EQ(stored->childName, duplicate.childName);
    EXPECT_EQ(stored->occurrenceIndex, duplicate.occurrenceIndex);
    EXPECT_EQ(stored->boolOp, duplicate.boolOp);
    EXPECT_TRUE(sameMatrix(stored->localToRoot, moved));

    Obol::InstanceStyle restyled = duplicate.style;
    restyled.lineWidth = 7.0f;
    ASSERT_TRUE(assembly->updateInstanceStyle(duplicateId, restyled));
    stored = assembly->getInstanceRecord(duplicateId);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored->occurrenceIndex, duplicate.occurrenceIndex);
    EXPECT_EQ(stored->boolOp, duplicate.boolOp);
    EXPECT_EQ(stored->style.lineWidth, restyled.lineWidth);

    Obol::InstanceRecord intersection = first;
    intersection.childName = "overlap";
    intersection.boolOp = 2;
    const Obol::InstanceId intersectionId =
        Obol::CadIdBuilder::instanceId("external-intersection-id");
    Obol::InstanceUpdate update;
    update.instance = intersectionId;
    update.record = intersection;
    ASSERT_TRUE(assembly->upsertInstances(
        std::vector<Obol::InstanceUpdate>(1, update)));
    stored = assembly->getInstanceRecord(intersectionId);
    ASSERT_TRUE(stored.has_value());
    EXPECT_TRUE(sameRecord(*stored, intersection));

    Obol::PartGeometryBuilder shaded;
    Obol::TriMesh triangle;
    triangle.positions = {SbVec3f(0.0f, 0.0f, 0.0f),
                          SbVec3f(1.0f, 0.0f, 0.0f),
                          SbVec3f(0.0f, 1.0f, 0.0f)};
    triangle.indices = {0, 1, 2};
    triangle.bounds.setBounds(SbVec3f(0.0f, 0.0f, 0.0f),
                              SbVec3f(1.0f, 1.0f, 0.0f));
    shaded.shaded = std::move(triangle);
    ASSERT_TRUE(admitAndUpsertPart(assembly, first.part, shaded));
    EXPECT_FALSE(assembly->hasProgressivePartLod());

    shaded.shaded->progressiveMinimumCut = 0;
    shaded.shaded->progressiveResidentCut = 15;
    shaded.shaded->progressiveCuts.resize(16);
    for (Obol::ProgressiveTriangleCut& cut : shaded.shaded->progressiveCuts) {
        cut.indexCount = 3;
        cut.positionCount = 3;
    }
    ASSERT_TRUE(admitAndUpsertPart(assembly, first.part, shaded));
    EXPECT_TRUE(assembly->hasProgressivePartLod());

    Obol::CadViewState viewState;
    viewState.progressiveCutCeiling = 5;
    viewState.progressiveCutNextFraction = 0.5f;
    size_t promotedParts = 0;
    for (size_t i = 0; i < 128; ++i) {
        const Obol::PartId part = Obol::CadIdBuilder::partId(
            std::string("fractional-part-") + std::to_string(i));
        const uint8_t firstCut =
            Obol::cadEffectiveProgressiveCut(viewState, part, 10);
        const uint8_t repeatedCut =
            Obol::cadEffectiveProgressiveCut(viewState, part, 10);
        if (firstCut == 6)
            ++promotedParts;
        if (firstCut != repeatedCut || (firstCut != 5 && firstCut != 6)) {
            promotedParts = 0;
            break;
        }
    }
    EXPECT_GT(promotedParts, 32u);
    EXPECT_LT(promotedParts, 96u);
    viewState.progressiveCutNextFraction = 0.0f;
    EXPECT_EQ(Obol::cadEffectiveProgressiveCut(
        viewState, first.part, 10), 5);
    viewState.progressiveCutNextFraction = 1.0f;
    EXPECT_EQ(Obol::cadEffectiveProgressiveCut(
        viewState, first.part, 10), 6);
    EXPECT_EQ(Obol::cadMaximumEffectiveProgressiveCut(
        viewState, 10), 6);

    unsigned int changeCount = 0;
    SoNodeSensor changeSensor(nodeChanged, &changeCount);
    changeSensor.setPriority(0);
    changeSensor.attach(assembly);
    Obol::PartUpdate sharedUpdate;
    sharedUpdate.part = first.part;
    const Obol::CadGeometryAdmission sharedAdmission =
        Obol::cadAdmitPartGeometry(shaded);
    ASSERT_TRUE(sharedAdmission);
    sharedUpdate.geometry = sharedAdmission.geometry;
    ASSERT_TRUE(assembly->upsertParts({sharedUpdate}));
    const unsigned int firstPublicationChanges = changeCount;
    ASSERT_TRUE(assembly->upsertParts({sharedUpdate}));
    EXPECT_GT(firstPublicationChanges, 0u);
    EXPECT_EQ(changeCount, firstPublicationChanges);
    changeSensor.detach();

    ASSERT_TRUE(admitAndUpsertPart(
        assembly, first.part, Obol::PartGeometryBuilder()));
    EXPECT_FALSE(assembly->hasProgressivePartLod());

    SoCADAssembly *emptyBoundsAssembly = new SoCADAssembly;
    emptyBoundsAssembly->ref();
    Obol::InstanceRecord emptyRecord;
    emptyRecord.part = Obol::CadIdBuilder::partId("empty-bounds-part");
    ASSERT_TRUE(admitAndUpsertPart(emptyBoundsAssembly,
        emptyRecord.part, Obol::PartGeometryBuilder()));
    ASSERT_TRUE(emptyBoundsAssembly->upsertInstanceAuto(emptyRecord));
    SoGetBoundingBoxAction emptyBoundsAction(SbViewportRegion(64, 64));
    emptyBoundsAction.apply(emptyBoundsAssembly);
    EXPECT_TRUE(emptyBoundsAction.getBoundingBox().isEmpty());
    emptyBoundsAssembly->unref();

    SoCADAssembly *conservativeBoundsAssembly = new SoCADAssembly;
    conservativeBoundsAssembly->ref();
    Obol::PartGeometryBuilder boundedPlaceholder;
    SbBox3f conservativeBounds;
    conservativeBounds.setBounds(SbVec3f(-2.0f, -3.0f, -4.0f),
                                 SbVec3f( 5.0f,  7.0f, 11.0f));
    boundedPlaceholder.conservativeBounds = conservativeBounds;
    Obol::InstanceRecord boundedRecord;
    boundedRecord.part =
        Obol::CadIdBuilder::partId("conservative-bounds-part");
    boundedRecord.localToRoot.setTranslate(SbVec3f(10.0f, 20.0f, 30.0f));
    ASSERT_TRUE(admitAndUpsertPart(conservativeBoundsAssembly,
        boundedRecord.part, boundedPlaceholder));
    ASSERT_TRUE(conservativeBoundsAssembly->upsertInstanceAuto(boundedRecord));
    SoGetBoundingBoxAction conservativeBoundsAction(SbViewportRegion(64, 64));
    conservativeBoundsAction.apply(conservativeBoundsAssembly);
    const SbBox3f transformedBounds =
        conservativeBoundsAction.getBoundingBox();
    EXPECT_FALSE(transformedBounds.isEmpty());
    EXPECT_EQ(transformedBounds.getMin(), SbVec3f(8.0f, 17.0f, 26.0f));
    EXPECT_EQ(transformedBounds.getMax(), SbVec3f(15.0f, 27.0f, 41.0f));
    conservativeBoundsAssembly->unref();

    Obol::WireRep progressiveWire;
    for (int i = 0; i < 12; ++i)
        progressiveWire.segmentPoints.push_back(SbVec3f(
            static_cast<float>(i), 0.0f, 0.0f));
    progressiveWire.progressiveMinimumCut = 2;
    progressiveWire.progressiveResidentCut = 5;
    progressiveWire.progressiveCuts.resize(6);
    progressiveWire.progressiveCuts[2].segmentFirst = 1;
    progressiveWire.progressiveCuts[2].segmentCount = 2;
    progressiveWire.progressiveCuts[5].segmentFirst = 4;
    progressiveWire.progressiveCuts[5].segmentCount = 9;
    EXPECT_EQ(progressiveWire.segmentFirstAtCut(0), 1u);
    EXPECT_EQ(progressiveWire.segmentCountAtCut(0), 2u);
    EXPECT_EQ(progressiveWire.segmentFirstAtCut(63), 4u);
    EXPECT_EQ(progressiveWire.segmentCountAtCut(63), 2u);

    assembly->unref();
}

TEST(CadInstanceRecords, InstanceTransformsMustBeInvertibleAndAffine)
{
    const Obol::InstanceId instance =
        Obol::CadIdBuilder::instanceId("transform-contract");

    SbMatrix projective = SbMatrix::identity();
    projective[0][3] = 0.25f;
    Obol::CadSceneValidation validation =
        Obol::cadValidateInstanceTransform(instance, projective);
    EXPECT_EQ(validation.error, Obol::CadSceneError::InvalidTransform);

    SbMatrix singular = SbMatrix::identity();
    singular[1][1] = 0.0f;
    validation = Obol::cadValidateInstanceTransform(instance, singular);
    EXPECT_EQ(validation.error, Obol::CadSceneError::InvalidTransform);

    SbMatrix nonUniform = SbMatrix::identity();
    nonUniform[0][0] = 2.0f;
    nonUniform[1][1] = 3.0f;
    nonUniform[2][2] = 4.0f;
    EXPECT_TRUE(Obol::cadValidateInstanceTransform(instance, nonUniform));

    SbMatrix anisotropic = SbMatrix::identity();
    anisotropic[0][0] = 5718.2002f;
    anisotropic[1][1] = 15.9003906f;
    anisotropic[2][2] = 3.20019531f;
    EXPECT_TRUE(Obol::cadValidateInstanceTransform(instance, anisotropic));

    SbMatrix nearlyDependent = SbMatrix::identity();
    nearlyDependent[1][0] = 1.0f;
    nearlyDependent[1][1] = std::numeric_limits<float>::epsilon();
    EXPECT_EQ(Obol::cadValidateInstanceTransform(instance, nearlyDependent).error,
        Obol::CadSceneError::InvalidTransform);
}

TEST(CadInstanceRecords, RejectsMalformedGeometryAtomically)
{
    SoCADAssembly::initClass();

    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();

    Obol::PartGeometryBuilder invalidGeometry;
    Obol::TriMesh invalidMesh;
    invalidMesh.positions = {
        SbVec3f(0.0f, 0.0f, 0.0f),
        SbVec3f(1.0f, 0.0f, 0.0f),
        SbVec3f(0.0f, 1.0f, 0.0f)
    };
    invalidMesh.bounds.setBounds(SbVec3f(0.0f, 0.0f, 0.0f),
        SbVec3f(1.0f, 1.0f, 0.0f));
    invalidMesh.indices = {0, 1, 7};
    invalidGeometry.shaded = invalidMesh;

    const Obol::PartId invalidPart =
        Obol::CadIdBuilder::partId("invalid-index-part");
    Obol::CadGeometryValidation result =
        admitAndUpsertPart(assembly, invalidPart, invalidGeometry);
    EXPECT_EQ(result.error, Obol::CadGeometryError::InvalidVertexIndex);
    EXPECT_EQ(result.elementIndex, 2u);
    EXPECT_EQ(assembly->partCount(), 0u);

    Obol::PartGeometryBuilder validGeometry = invalidGeometry;
    validGeometry.shaded->indices[2] = 2;
    const Obol::PartId validPart =
        Obol::CadIdBuilder::partId("valid-part");

    Obol::PartGeometryBuilder invalidProgression = validGeometry;
    invalidProgression.shaded->progressiveMinimumCut = 0;
    invalidProgression.shaded->progressiveResidentCut = 1;
    invalidProgression.shaded->progressiveCuts.resize(2);
    invalidProgression.shaded->progressiveCuts[0].indexCount = 3;
    invalidProgression.shaded->progressiveCuts[0].positionCount = 3;
    invalidProgression.shaded->progressiveCuts[1].indexCount = 0;
    invalidProgression.shaded->progressiveCuts[1].positionCount = 0;
    result = admitAndUpsertPart(assembly, validPart, invalidProgression);
    EXPECT_EQ(result.error, Obol::CadGeometryError::InvalidProgressiveOrder);
    EXPECT_EQ(assembly->partCount(), 0u);

    Obol::PartGeometryBuilder progressiveWireGeometry;
    Obol::WireRep certifiedWire;
    certifiedWire.bounds = SbBox3f(SbVec3f(0.0f, 0.0f, 0.0f),
        SbVec3f(2.0f, 1.0f, 0.0f));
    certifiedWire.segmentPoints = {
        SbVec3f(0.0f, 0.0f, 0.0f), SbVec3f(1.0f, 0.0f, 0.0f),
        SbVec3f(1.0f, 0.0f, 0.0f), SbVec3f(2.0f, 1.0f, 0.0f)
    };
    certifiedWire.progressiveMinimumCut = 0;
    certifiedWire.progressiveResidentCut = 1;
    certifiedWire.progressiveCuts.resize(2);
    certifiedWire.progressiveCuts[0].segmentCount = 1;
    certifiedWire.progressiveCuts[0].maximumNormalizedError = 0.25f;
    certifiedWire.progressiveCuts[1].segmentCount = 2;
    certifiedWire.progressiveCuts[1].maximumNormalizedError = 0.0f;
    progressiveWireGeometry.wire = certifiedWire;
    EXPECT_TRUE(Obol::cadValidatePartGeometry(progressiveWireGeometry));

    progressiveWireGeometry.wire->progressiveCuts[1]
        .maximumNormalizedError = 0.5f;
    result = Obol::cadValidatePartGeometry(progressiveWireGeometry);
    EXPECT_EQ(result.error, Obol::CadGeometryError::InvalidProgressiveOrder);

    progressiveWireGeometry.wire->progressiveCuts[0]
        .maximumNormalizedError = 0.25f;
    progressiveWireGeometry.wire->progressiveCuts[1]
        .maximumNormalizedError = -1.0f;
    result = Obol::cadValidatePartGeometry(progressiveWireGeometry);
    EXPECT_EQ(result.error, Obol::CadGeometryError::InvalidProgressiveOrder);

    result = admitAndUpsertPart(assembly, validPart, validGeometry);
    EXPECT_TRUE(result.valid());
    EXPECT_EQ(assembly->partCount(), 1u);

    /* A whole-scene structural overview stays visible in shaded mode but is
     * intentionally not collapsed to a point.  Those are independent
     * presentation properties. */
    Obol::PartGeometryBuilder structuralOverview;
    structuralOverview.structuralProxy = true;
    structuralOverview.conservativeBounds = SbBox3f(
        SbVec3f(-1.0f, -1.0f, -1.0f), SbVec3f(1.0f, 1.0f, 1.0f));
    EXPECT_TRUE(Obol::cadValidatePartGeometry(structuralOverview));

    Obol::PartGeometryBuilder invalidSubpixelProxy;
    invalidSubpixelProxy.subpixelProxyEligible = true;
    result = Obol::cadValidatePartGeometry(invalidSubpixelProxy);
    EXPECT_EQ(result.error, Obol::CadGeometryError::InvalidSubpixelProxy);

    Obol::PartGeometryBuilder wireSubpixelProxy;
    wireSubpixelProxy.subpixelProxyEligible = true;
    Obol::WireRep proxyWire;
    proxyWire.bounds = SbBox3f(SbVec3f(-2.0f, -1.0f, 0.0f),
        SbVec3f(2.0f, 1.0f, 0.0f));
    proxyWire.polylines.push_back({
        {SbVec3f(-2.0f, 0.0f, 0.0f), SbVec3f(2.0f, 0.0f, 0.0f)}, 0});
    wireSubpixelProxy.wire = std::move(proxyWire);
    EXPECT_TRUE(Obol::cadValidatePartGeometry(wireSubpixelProxy));

    Obol::PartUpdate nullUpdate;
    nullUpdate.part = invalidPart;
    result = assembly->upsertParts({nullUpdate});
    EXPECT_EQ(result.error, Obol::CadGeometryError::NullGeometry);
    EXPECT_EQ(assembly->partCount(), 1u);

    assembly->unref();
}

TEST(CadInstanceRecords, RejectsMalformedSceneMutationsAtomically)
{
    SoCADAssembly::initClass();

    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();

    const Obol::PartId part = Obol::CadIdBuilder::partId("scene-part");
    Obol::InstanceRecord valid;
    valid.part = part;
    valid.parent = Obol::CadIdBuilder::rootInstance();
    valid.childName = "valid";

    Obol::InstanceRecord invalid = valid;
    invalid.childName = "invalid";
    invalid.localToRoot[1][2] =
        (std::numeric_limits<float>::quiet_NaN)();

    Obol::InstanceUpdate validUpdate;
    validUpdate.instance = Obol::CadIdBuilder::instanceId("valid-instance");
    validUpdate.record = valid;
    Obol::InstanceUpdate invalidUpdate;
    invalidUpdate.instance =
        Obol::CadIdBuilder::instanceId("invalid-instance");
    invalidUpdate.record = invalid;

    Obol::CadSceneValidation validation =
        assembly->upsertInstances({validUpdate, invalidUpdate});
    EXPECT_EQ(validation.error, Obol::CadSceneError::NonFiniteTransform);
    EXPECT_EQ(validation.updateIndex, 1u);
    EXPECT_EQ(assembly->instanceCount(), 0u);

    validation = assembly->upsertInstance(validUpdate.instance, valid);
    ASSERT_TRUE(validation);
    const std::optional<Obol::InstanceRecord> before =
        assembly->getInstanceRecord(validUpdate.instance);
    ASSERT_TRUE(before.has_value());

    validation = assembly->updateInstanceTransform(
        validUpdate.instance, invalid.localToRoot);
    EXPECT_EQ(validation.error, Obol::CadSceneError::NonFiniteTransform);
    const std::optional<Obol::InstanceRecord> afterTransform =
        assembly->getInstanceRecord(validUpdate.instance);
    ASSERT_TRUE(afterTransform.has_value());
    EXPECT_EQ(afterTransform->localToRoot, before->localToRoot);

    Obol::InstanceStyle invalidStyle = valid.style;
    invalidStyle.lineWidth = 0.0f;
    validation = assembly->updateInstanceStyle(
        validUpdate.instance, invalidStyle);
    EXPECT_EQ(validation.error, Obol::CadSceneError::InvalidStyle);
    const std::optional<Obol::InstanceRecord> afterStyle =
        assembly->getInstanceRecord(validUpdate.instance);
    ASSERT_TRUE(afterStyle.has_value());
    EXPECT_EQ(afterStyle->style.lineWidth, before->style.lineWidth);

    invalidStyle = valid.style;
    invalidStyle.hasColorOverride = true;
    invalidStyle.color = SbColor4f(-0.01f, 0.5f, 0.5f, 1.0f);
    validation = assembly->updateInstanceStyle(
        validUpdate.instance, invalidStyle);
    EXPECT_EQ(validation.error, Obol::CadSceneError::InvalidStyle);
    invalidStyle.color = SbColor4f(0.5f, 1.01f, 0.5f, 1.0f);
    validation = assembly->updateInstanceStyle(
        validUpdate.instance, invalidStyle);
    EXPECT_EQ(validation.error, Obol::CadSceneError::InvalidStyle);
    const std::optional<Obol::InstanceRecord> afterInvalidColors =
        assembly->getInstanceRecord(validUpdate.instance);
    ASSERT_TRUE(afterInvalidColors.has_value());
    EXPECT_EQ(afterInvalidColors->style.color, before->style.color);

    Obol::InstanceStyleUpdate validStyleUpdate;
    validStyleUpdate.instance = validUpdate.instance;
    validStyleUpdate.style = valid.style;
    Obol::InstanceStyleUpdate missingStyleUpdate = validStyleUpdate;
    missingStyleUpdate.instance =
        Obol::CadIdBuilder::instanceId("missing-instance");
    validation = assembly->updateInstanceStyles(
        {validStyleUpdate, missingStyleUpdate});
    EXPECT_EQ(validation.error, Obol::CadSceneError::MissingInstance);
    EXPECT_EQ(validation.updateIndex, 1u);

    Obol::InstanceLodUpdate missingCut;
    missingCut.instance = missingStyleUpdate.instance;
    validation = assembly->updateInstanceCuts({missingCut});
    EXPECT_EQ(validation.error, Obol::CadSceneError::MissingInstance);
    EXPECT_EQ(validation.updateIndex, 0u);

    invalid.part = Obol::PartId();
    const Obol::CadInstanceUpdateResult invalidAuto =
        assembly->upsertInstanceAuto(invalid);
    EXPECT_EQ(invalidAuto.validation.error,
        Obol::CadSceneError::NonFiniteTransform);
    EXPECT_FALSE(invalidAuto.instance.isValid());
    EXPECT_EQ(assembly->instanceCount(), 1u);

    assembly->unref();
}

TEST(CadInstanceRecords, BatchScopesNestAndPurePreflightDoesNotMutate)
{
    SoCADAssembly::initClass();

    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();
    unsigned int changeCount = 0;
    SoNodeSensor changeSensor(nodeChanged, &changeCount);
    changeSensor.setPriority(0);
    changeSensor.attach(assembly);

    Obol::PartGeometryBuilder geometry;
    geometry.conservativeBounds = SbBox3f(
        SbVec3f(-1.0f, -1.0f, -1.0f), SbVec3f(1.0f, 1.0f, 1.0f));
    const Obol::PartId part =
        Obol::CadIdBuilder::partId("batch-scope-part");
    {
        auto outer = assembly->batchUpdate();
        auto inner = assembly->batchUpdate();
        ASSERT_TRUE(admitAndUpsertPart(assembly, part, geometry));
        inner.finish();
        EXPECT_EQ(changeCount, 0u);
        outer.finish();
        EXPECT_GT(changeCount, 0u);
    }
    const unsigned int committedChanges = changeCount;

    Obol::PartGeometryBuilder malformed = geometry;
    Obol::TriMesh mesh;
    mesh.positions = {SbVec3f(0.0f, 0.0f, 0.0f)};
    mesh.indices = {0, 0, 4};
    mesh.bounds.setBounds(mesh.positions.front(), mesh.positions.front());
    malformed.shaded = std::move(mesh);
    const Obol::CadGeometryValidation preflight =
        Obol::cadValidatePartGeometry(malformed);
    EXPECT_EQ(preflight.error, Obol::CadGeometryError::InvalidVertexIndex);
    EXPECT_EQ(assembly->partCount(), 1u);
    EXPECT_EQ(changeCount, committedChanges);

    changeSensor.detach();
    assembly->unref();
}

TEST(CadInstanceRecords, CompleteReplacementRejectsBeforeClearingLiveScene)
{
    SoCADAssembly::initClass();

    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();

    unsigned int changeCount = 0;
    SoNodeSensor changeSensor(nodeChanged, &changeCount);
    changeSensor.setPriority(0);
    changeSensor.attach(assembly);

    Obol::PartGeometryBuilder geometry;
    geometry.conservativeBounds = SbBox3f(
        SbVec3f(-1.0f, -1.0f, -1.0f), SbVec3f(1.0f, 1.0f, 1.0f));
    const auto admitted = Obol::cadAdmitPartGeometry(geometry);
    ASSERT_TRUE(admitted);

    const Obol::PartId firstPart =
        Obol::CadIdBuilder::partId("replacement-first-part");
    const Obol::InstanceId firstInstance =
        Obol::CadIdBuilder::instanceId("replacement-first-instance");
    Obol::InstanceRecord firstRecord;
    firstRecord.part = firstPart;
    const Obol::CadSceneReplacementResult first = assembly->replaceScene(
        {{firstPart, admitted.geometry, false}},
        {{firstInstance, firstRecord}});
    ASSERT_TRUE(first);
    EXPECT_GT(changeCount, 0u);
    EXPECT_EQ(assembly->partCount(), 1u);
    EXPECT_EQ(assembly->instanceCount(), 1u);
    const unsigned int committedChanges = changeCount;

    Obol::InstanceRecord malformedRecord = firstRecord;
    malformedRecord.part = Obol::PartId();
    const Obol::CadSceneReplacementResult rejected = assembly->replaceScene(
        {{Obol::CadIdBuilder::partId("replacement-second-part"),
          admitted.geometry, false}},
        {{Obol::CadIdBuilder::instanceId("replacement-second-instance"),
          malformedRecord}});
    EXPECT_EQ(rejected.error,
        Obol::CadSceneReplacementError::Instances);
    EXPECT_EQ(rejected.instances.error, Obol::CadSceneError::InvalidPartId);
    EXPECT_EQ(assembly->partCount(), 1u);
    EXPECT_EQ(assembly->instanceCount(), 1u);
    EXPECT_TRUE(assembly->getInstanceRecord(firstInstance).has_value());
    EXPECT_EQ(changeCount, committedChanges);
    EXPECT_STREQ(Obol::cadSceneReplacementErrorName(
        Obol::CadSceneReplacementError::ResourceUnavailable),
        "resource-unavailable");

    size_t readCount = 0;
    const std::vector<Obol::PartUpdate> parts = {
        {firstPart, admitted.geometry, false}
    };
    const auto invalidReader = [&](size_t index) {
        EXPECT_EQ(index, readCount++);
        EXPECT_EQ(assembly->instanceCount(), 1u);
        EXPECT_EQ(changeCount, committedChanges);
        Obol::InstanceUpdate update;
        update.instance = Obol::CadIdBuilder::instanceId(
            "reader-instance-" + std::to_string(index));
        update.record = index == 0 ? firstRecord : malformedRecord;
        return update;
    };
    const auto invalidTail = assembly->replaceScene(parts, 2, invalidReader);
    EXPECT_EQ(readCount, 2u);
    EXPECT_EQ(invalidTail.error, Obol::CadSceneReplacementError::Instances);
    EXPECT_EQ(invalidTail.instances.updateIndex, 1u);
    EXPECT_TRUE(assembly->getInstanceRecord(firstInstance).has_value());
    EXPECT_EQ(changeCount, committedChanges);

    const auto exhausted = assembly->replaceScene(parts, 1,
        [](size_t) -> Obol::InstanceUpdate { throw std::bad_alloc(); });
    EXPECT_EQ(exhausted.error,
        Obol::CadSceneReplacementError::ResourceUnavailable);
    EXPECT_TRUE(assembly->getInstanceRecord(firstInstance).has_value());
    EXPECT_EQ(changeCount, committedChanges);

    readCount = 0;
    const size_t replacementCount = 3;
    const auto generated = assembly->replaceScene(parts, replacementCount,
        [&](size_t index) {
            EXPECT_EQ(index, readCount++);
            EXPECT_EQ(changeCount, committedChanges);
            Obol::InstanceUpdate update;
            update.instance = Obol::CadIdBuilder::instanceId(
                "reader-instance-" + std::to_string(index));
            update.record = firstRecord;
            update.record.localToRoot.setTranslate(
                SbVec3f(static_cast<float>(index), 0.0f, 0.0f));
            return update;
        });
    ASSERT_TRUE(generated);
    EXPECT_EQ(readCount, replacementCount);
    EXPECT_EQ(assembly->instanceCount(), replacementCount);
    EXPECT_FALSE(assembly->getInstanceRecord(firstInstance).has_value());
    EXPECT_GT(changeCount, committedChanges);
    for (size_t index = 0; index < replacementCount; ++index) {
        const auto record = assembly->getInstanceRecord(
            Obol::CadIdBuilder::instanceId(
                "reader-instance-" + std::to_string(index)));
        ASSERT_TRUE(record.has_value());
        EXPECT_FLOAT_EQ(record->localToRoot[3][0], static_cast<float>(index));
    }

    changeSensor.detach();
    assembly->unref();
}

TEST(CadInstanceRecords, SparseMutationRejectsBeforeChangingLiveScene)
{
    SoCADAssembly::initClass();

    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();

    Obol::PartGeometryBuilder geometry;
    geometry.conservativeBounds = SbBox3f(
        SbVec3f(-1.0f, -1.0f, -1.0f), SbVec3f(1.0f, 1.0f, 1.0f));
    const auto admitted = Obol::cadAdmitPartGeometry(std::move(geometry));
    ASSERT_TRUE(admitted);

    const Obol::PartId part =
        Obol::CadIdBuilder::partId("sparse-rejected-part");
    const Obol::InstanceId instance =
        Obol::CadIdBuilder::instanceId("sparse-rejected-instance");
    Obol::InstanceRecord record;
    record.part = part;

    Obol::CadSceneMutation mutation;
    mutation.parts.push_back({part, admitted.geometry, false});
    mutation.instances.push_back({instance, record});
    mutation.styles.push_back({
        Obol::CadIdBuilder::instanceId("missing-style-target"),
        Obol::InstanceStyle()});

    const Obol::CadSceneMutationResult rejected =
        assembly->applySceneMutation(mutation);
    EXPECT_EQ(rejected.domain, Obol::CadSceneMutationDomain::Styles);
    EXPECT_EQ(rejected.scene.error, Obol::CadSceneError::MissingInstance);
    EXPECT_EQ(assembly->partCount(), 0u);
    EXPECT_EQ(assembly->instanceCount(), 0u);

    assembly->unref();
}

TEST(CadInstanceRecords, SparseMutationCommitsOneValidatedDelta)
{
    SoCADAssembly::initClass();

    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();

    Obol::PartGeometryBuilder geometry;
    geometry.conservativeBounds = SbBox3f(
        SbVec3f(-1.0f, -1.0f, -1.0f), SbVec3f(1.0f, 1.0f, 1.0f));
    const auto admitted = Obol::cadAdmitPartGeometry(std::move(geometry));
    ASSERT_TRUE(admitted);

    const Obol::PartId part =
        Obol::CadIdBuilder::partId("sparse-committed-part");
    const Obol::InstanceId instance =
        Obol::CadIdBuilder::instanceId("sparse-committed-instance");
    Obol::InstanceRecord record;
    record.part = part;
    Obol::InstanceStyle style;
    style.hasColorOverride = true;
    style.color = SbColor4f(0.2f, 0.3f, 0.4f, 1.0f);

    Obol::CadSceneMutation mutation;
    mutation.parts.push_back({part, admitted.geometry, false});
    mutation.instances.push_back({instance, record});
    mutation.styles.push_back({instance, style});
    mutation.cuts.push_back({instance, 3u});

    const Obol::CadSceneMutationResult committed =
        assembly->applySceneMutation(mutation);
    ASSERT_TRUE(committed);
    ASSERT_EQ(assembly->partCount(), 1u);
    ASSERT_EQ(assembly->instanceCount(), 1u);
    const std::optional<Obol::InstanceRecord> stored =
        assembly->getInstanceRecord(instance);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored->lodCut, 3u);
    EXPECT_TRUE(stored->style.hasColorOverride);
    EXPECT_EQ(stored->style.color, style.color);

    Obol::CadSceneMutation conflict;
    conflict.instances.push_back({instance, record});
    conflict.removedInstances.push_back(instance);
    const Obol::CadSceneMutationResult rejected =
        assembly->applySceneMutation(conflict);
    EXPECT_EQ(rejected.domain,
        Obol::CadSceneMutationDomain::RemovedInstances);
    EXPECT_TRUE(assembly->getInstanceRecord(instance).has_value());

    assembly->unref();
}

TEST(CadInstanceRecords, SparseMutationRollsBackAllocationFailure)
{
    SoCADAssembly::initClass();

    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();
    unsigned int changeCount = 0;
    SoNodeSensor changeSensor(nodeChanged, &changeCount);
    changeSensor.attach(assembly);

    Obol::PartGeometryBuilder oldBuilder;
    oldBuilder.conservativeBounds = SbBox3f(
        SbVec3f(-1.0f, -1.0f, -1.0f), SbVec3f(1.0f, 1.0f, 1.0f));
    const auto oldGeometry =
        Obol::cadAdmitPartGeometry(std::move(oldBuilder));
    ASSERT_TRUE(oldGeometry);
    Obol::PartGeometryBuilder replacementBuilder;
    replacementBuilder.conservativeBounds = SbBox3f(
        SbVec3f(-4.0f, -4.0f, -4.0f), SbVec3f(4.0f, 4.0f, 4.0f));
    const auto replacementGeometry =
        Obol::cadAdmitPartGeometry(std::move(replacementBuilder));
    ASSERT_TRUE(replacementGeometry);
    Obol::PartGeometryBuilder targetBuilder;
    targetBuilder.conservativeBounds = SbBox3f(
        SbVec3f(8.0f, 8.0f, 8.0f), SbVec3f(9.0f, 9.0f, 9.0f));
    const auto targetGeometry =
        Obol::cadAdmitPartGeometry(std::move(targetBuilder));
    ASSERT_TRUE(targetGeometry);

    const Obol::PartId oldPart =
        Obol::CadIdBuilder::partId("rollback-old-part");
    const Obol::PartId targetPart =
        Obol::CadIdBuilder::partId("rollback-target-part");
    const Obol::InstanceId instance =
        Obol::CadIdBuilder::instanceId("rollback-instance");
    const Obol::InstanceId peer =
        Obol::CadIdBuilder::instanceId("rollback-peer");

    Obol::InstanceRecord preceding;
    preceding.part = oldPart;
    preceding.childName = "preceding";
    preceding.occurrenceIndex = 7;
    preceding.lodCut = 2;
    preceding.style.hasColorOverride = true;
    preceding.style.color = SbColor4f(0.1f, 0.2f, 0.3f, 0.4f);
    Obol::InstanceRecord peerRecord;
    peerRecord.part = oldPart;
    ASSERT_TRUE(assembly->replaceScene(
        {{oldPart, oldGeometry.geometry, false},
         {targetPart, targetGeometry.geometry, false}},
        {{instance, preceding}, {peer, peerRecord}}));
    const unsigned int committedChanges = changeCount;

    Obol::InstanceRecord replacement = preceding;
    replacement.part = targetPart;
    replacement.childName = "replacement";
    replacement.occurrenceIndex = 23;
    replacement.localToRoot.setTranslate(SbVec3f(3.0f, 2.0f, 1.0f));
    Obol::InstanceStyle replacementStyle;
    replacementStyle.hasColorOverride = true;
    replacementStyle.color = SbColor4f(0.8f, 0.7f, 0.6f, 0.5f);

    Obol::CadSceneMutation mutation;
    mutation.parts.push_back(
        {oldPart, replacementGeometry.geometry, false});
    mutation.instances.push_back({instance, replacement});
    mutation.styles.push_back({instance, replacementStyle});
    mutation.cuts.push_back({instance, 5u});

    for (unsigned int failurePoint = 1; failurePoint <= 4;
            ++failurePoint) {
        Obol::internal::cadSetSceneMutationFailurePointForTesting(
            failurePoint);
        const Obol::CadSceneMutationResult failed =
            assembly->applySceneMutation(mutation);
        EXPECT_EQ(failed.domain,
            Obol::CadSceneMutationDomain::ResourceUnavailable);
        EXPECT_STREQ(Obol::cadSceneMutationDomainName(failed.domain),
            "resource-unavailable");
        EXPECT_EQ(assembly->partGeometry(oldPart),
            oldGeometry.geometry.get());
        EXPECT_EQ(assembly->partCount(), 2u);
        EXPECT_EQ(assembly->instanceCount(), 2u);
        const std::optional<Obol::InstanceRecord> stored =
            assembly->getInstanceRecord(instance);
        ASSERT_TRUE(stored.has_value());
        EXPECT_EQ(stored->part, preceding.part);
        EXPECT_EQ(stored->childName, preceding.childName);
        EXPECT_EQ(stored->occurrenceIndex, preceding.occurrenceIndex);
        EXPECT_EQ(stored->lodCut, preceding.lodCut);
        EXPECT_EQ(stored->style.hasColorOverride,
            preceding.style.hasColorOverride);
        EXPECT_EQ(stored->style.color, preceding.style.color);
        ASSERT_TRUE(assembly->getInstanceRecord(peer).has_value());
        EXPECT_EQ(changeCount, committedChanges);
    }

    changeSensor.detach();
    assembly->unref();
}

TEST(CadInstanceRecords, PointProtectionRevisionTracksImplicitRemoval)
{
    SoCADAssembly::initClass();
    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();

    Obol::PartGeometryBuilder builder;
    builder.conservativeBounds = SbBox3f(
        SbVec3f(-1.0f, -1.0f, -1.0f), SbVec3f(1.0f, 1.0f, 1.0f));
    const Obol::CadGeometryAdmission geometry =
        Obol::cadAdmitPartGeometry(std::move(builder));
    ASSERT_TRUE(geometry);
    const Obol::PartId part =
        Obol::CadIdBuilder::partId("protection-revision-part");
    const Obol::InstanceId first =
        Obol::CadIdBuilder::instanceId("protection-revision-first");
    const Obol::InstanceId second =
        Obol::CadIdBuilder::instanceId("protection-revision-second");
    Obol::InstanceRecord record;
    record.part = part;
    ASSERT_TRUE(assembly->replaceScene(
        {{part, geometry.geometry, false}},
        {{first, record}, {second, record}}));

    assembly->setPointProxyProtectedInstances({first, second});
    const uint64_t beforeRemove =
        assembly->pointProxyProtectionRevision();
    assembly->removeInstance(first);
    EXPECT_NE(assembly->pointProxyProtectionRevision(), beforeRemove);
    EXPECT_EQ(assembly->pointProxyProtectedInstances(),
        std::vector<Obol::InstanceId>({second}));

    const uint64_t beforeClear =
        assembly->pointProxyProtectionRevision();
    assembly->clear();
    EXPECT_NE(assembly->pointProxyProtectionRevision(), beforeClear);
    EXPECT_EQ(assembly->lastClassifiedPointProxyProtectionRevision(),
        assembly->pointProxyProtectionRevision());
    EXPECT_TRUE(assembly->pointProxyProtectedInstances().empty());

    ASSERT_TRUE(assembly->replaceScene(
        {{part, geometry.geometry, false}}, {{second, record}}));
    assembly->setPointProxyProtectedInstances({second});
    const uint64_t beforeReplace =
        assembly->pointProxyProtectionRevision();
    ASSERT_TRUE(assembly->replaceScene(
        {{part, geometry.geometry, false}}, {{first, record}}));
    EXPECT_NE(assembly->pointProxyProtectionRevision(), beforeReplace);
    EXPECT_TRUE(assembly->pointProxyProtectedInstances().empty());

    assembly->unref();
}

TEST(CadInstanceRecords, UnpickableSetIgnoresUnknownIdsAndNoOpUpdates)
{
    SoCADAssembly::initClass();
    SoCADAssembly *assembly = new SoCADAssembly;
    assembly->ref();

    unsigned int changeCount = 0;
    SoNodeSensor changeSensor(nodeChanged, &changeCount);
    changeSensor.setPriority(0);
    changeSensor.attach(assembly);

    const Obol::InstanceId missing =
        Obol::CadIdBuilder::instanceId("unpickable-missing");
    assembly->setUnpickableInstances({missing});
    EXPECT_EQ(changeCount, 0u);

    Obol::PartGeometryBuilder builder;
    builder.conservativeBounds = SbBox3f(
        SbVec3f(-1.0f, -1.0f, -1.0f), SbVec3f(1.0f, 1.0f, 1.0f));
    const Obol::CadGeometryAdmission geometry =
        Obol::cadAdmitPartGeometry(std::move(builder));
    ASSERT_TRUE(geometry);
    const Obol::PartId part =
        Obol::CadIdBuilder::partId("unpickable-part");
    const Obol::InstanceId instance =
        Obol::CadIdBuilder::instanceId("unpickable-instance");
    Obol::InstanceRecord record;
    record.part = part;
    ASSERT_TRUE(assembly->replaceScene(
        {{part, geometry.geometry, false}}, {{instance, record}}));

    const unsigned int beforePolicy = changeCount;
    assembly->setUnpickableInstances({missing, instance, instance});
    EXPECT_GT(changeCount, beforePolicy);
    const unsigned int afterPolicy = changeCount;
    assembly->setUnpickableInstances({instance, missing});
    EXPECT_EQ(changeCount, afterPolicy);

    changeSensor.detach();
    assembly->unref();
}


TEST(CadAssemblyPicking, WireRayTraversalHonorsSelectionAndVisibility)
{
    SoCADAssembly::initClass();
    auto *root = new SoSeparator;
    root->ref();
    const std::unique_ptr<SoSeparator, void (*)(SoSeparator *)> owner(
        root, [](SoSeparator *node) { node->unref(); });
    auto *view = new SoCADViewState;
    view->drawMode = SoCADViewState::WIREFRAME;
    root->addChild(view);
    auto *assembly = new SoCADAssembly;
    root->addChild(assembly);

    Obol::PartGeometryBuilder builder;
    Obol::WireRep wire;
    wire.segmentPoints = {SbVec3f(-1, 0, 0), SbVec3f(1, 0, 0)};
    wire.segmentIds = {1};
    wire.bounds = SbBox3f(wire.segmentPoints.front(), wire.segmentPoints.back());
    builder.wire = std::move(wire);
    const auto geometry = Obol::cadAdmitPartGeometry(std::move(builder));
    ASSERT_TRUE(geometry);
    const auto part = Obol::CadIdBuilder::partId("pick-traversal-part");
    const auto instance = Obol::CadIdBuilder::instanceId("pick-traversal-instance");
    Obol::InstanceRecord record;
    record.part = part;
    record.localToRoot.setTranslate(SbVec3f(3, 0, 0));
    ASSERT_TRUE(assembly->replaceScene({{part, geometry.geometry, false}}, {{instance, record}}));

    const auto hit = [&] {
        SoRayPickAction action(SbViewportRegion(128, 128));
        action.setRay(SbVec3f(3, 0, 5), SbVec3f(0, 0, -1));
        action.apply(root);
        return action.getPickedPoint() != nullptr;
    };
    ASSERT_TRUE(hit());
    assembly->setUnpickableInstances({instance});
    EXPECT_FALSE(hit());
    assembly->setUnpickableInstances({});
    EXPECT_TRUE(hit());
    assembly->setHiddenInstances({instance});
    EXPECT_FALSE(hit());
    assembly->setHiddenInstances({});
    EXPECT_TRUE(hit());
}

TEST(CadDisplayPlane, ProjectionKeepsPixelOffsetsAcrossCamerasAndPlacements)
{
    Obol::CadDisplayPlane plane;
    plane.anchor = SbVec3f(1, 2, 0);
    plane.pixelsPerUnit = 2.0f;
    SbMatrix placement;
    placement.setTransform(SbVec3f(-1, -2, -3),
        SbRotation(SbVec3f(0, 0, 1), 0.4f), SbVec3f(2, 3, 1));
    for (const SbVec2s size : {SbVec2s(200, 100), SbVec2s(480, 320)}) {
        for (const bool perspective : {false, true}) {
            SbViewVolume volume;
            if (perspective)
                volume.perspective(0.7f, float(size[0]) / size[1], 1, 100);
            else
                volume.ortho(-5, 5, -3, 3, 1, 100);
            volume.translateCamera(SbVec3f(0, 0, 10));
            const SbMatrix projection = volume.getMatrix();
            SbMatrix projected;
            ASSERT_TRUE(Obol::cadDisplayPlaneTransform(plane, placement,
                projection, size, projected));
            SbVec3f anchor, offset;
            placement.multVecMatrix(plane.anchor, anchor);
            projection.multVecMatrix(anchor, anchor);
            projected.multVecMatrix(SbVec3f(12, 7, 0), offset);
            projection.multVecMatrix(offset, offset);
            EXPECT_NEAR((offset[0] - anchor[0]) * size[0] * 0.5f, 24.0f, 0.001f);
            EXPECT_NEAR((offset[1] - anchor[1]) * size[1] * 0.5f, 14.0f, 0.001f);
            EXPECT_NEAR(offset[2], anchor[2], 0.0001f);
        }
    }
    SbMatrix unchanged = placement;
    EXPECT_FALSE(Obol::cadDisplayPlaneTransform(plane, placement,
        SbMatrix::identity(), SbVec2s(0, 100), unchanged));
    EXPECT_EQ(unchanged, placement);
    plane.pixelsPerUnit = -1.0f;
    Obol::PartGeometryBuilder invalid;
    invalid.displayPlane = plane;
    EXPECT_FALSE(Obol::cadAdmitPartGeometry(std::move(invalid)));
}

TEST(CadDisplayPlane, PickingAndBoundsFollowTheActiveCamera)
{
    SoCADAssembly::initClass();
    auto *root = new SoSeparator;
    root->ref();
    const std::unique_ptr<SoSeparator, void (*)(SoSeparator *)> owner(
        root, [](SoSeparator *node) { node->unref(); });
    auto *camera = new SoOrthographicCamera;
    camera->position = SbVec3f(0, 0, 10);
    camera->nearDistance = 1.0f;
    camera->farDistance = 100.0f;
    root->addChild(camera);
    auto *policy = new SoCADViewState;
    policy->drawMode = SoCADViewState::WIREFRAME;
    root->addChild(policy);
    auto *assembly = new SoCADAssembly;
    root->addChild(assembly);
    Obol::PartGeometryBuilder builder;
    builder.displayPlane = Obol::CadDisplayPlane();
    Obol::WireRep wire;
    wire.segmentPoints = {SbVec3f(20, 0, 0), SbVec3f(40, 0, 0)};
    wire.bounds = SbBox3f(wire.segmentPoints.front(), wire.segmentPoints.back());
    builder.wire = std::move(wire);
    const auto admitted = Obol::cadAdmitPartGeometry(std::move(builder));
    ASSERT_TRUE(admitted);
    const auto part = Obol::CadIdBuilder::partId("display-plane-part");
    const auto instance = Obol::CadIdBuilder::instanceId("display-plane-instance");
    Obol::InstanceRecord record;
    record.part = part;
    ASSERT_TRUE(assembly->replaceScene({{part, admitted.geometry, false}}, {{instance, record}}));
    const SbViewportRegion viewport(200, 200);
    for (const float height : {4.0f, 8.0f, 4.0f}) {
        camera->height = height;
        SoGetBoundingBoxAction bounds(viewport);
        bounds.apply(root);
        EXPECT_NEAR(bounds.getBoundingBox().getMin()[0], height * 0.1f, 0.0001f);
        EXPECT_NEAR(bounds.getBoundingBox().getMax()[0], height * 0.2f, 0.0001f);
        SoRayPickAction hit(viewport);
        hit.setPoint(SbVec2s(130, 100));
        hit.setRadius(1.0f);
        hit.apply(root);
        EXPECT_NE(hit.getPickedPoint(), nullptr);
        SoRayPickAction miss(viewport);
        miss.setPoint(SbVec2s(180, 100));
        miss.setRadius(1.0f);
        miss.apply(root);
        EXPECT_EQ(miss.getPickedPoint(), nullptr);
        EXPECT_EQ(assembly->getInstanceRecord(instance)->localToRoot, SbMatrix::identity());
    }
}

} // namespace

TEST(CadWireStyles, AdmissionAndClippedRuns)
{
    Obol::PartGeometryBuilder builder;
    Obol::WireRep wire;
    wire.bounds = SbBox3f(SbVec3f(0, 0, 0), SbVec3f(4, 0, 0));
    for (int i = 0; i < 4; ++i) {
        wire.segmentPoints.emplace_back(float(i), 0, 0);
        wire.segmentPoints.emplace_back(float(i + 1), 0, 0);
    }
    Obol::WireStyle wide;
    wide.widthScale = 4.5f;
    wide.colorValid = true;
    wide.color = SbColor4f(1.0f, 0.25f, 0.0f, 0.75f);
    wide.patternValid = true;
    wide.linePattern = 0x1111u;
    Obol::WireStyle narrow;
    narrow.widthScale = 2.0f;
    wire.styleRuns = {{1, wide}, {3, narrow}};
    builder.wire = wire;
    auto admitted = Obol::cadAdmitPartGeometry(builder);
    ASSERT_TRUE(admitted);
    const auto& retained = *admitted.geometry.get()->wire;
    EXPECT_FLOAT_EQ(retained.styleAtSegment(0).widthScale, 1.0f);
    EXPECT_FLOAT_EQ(retained.styleAtSegment(1).widthScale, 4.5f);
    EXPECT_EQ(retained.styleAtSegment(1).color, wide.color);
    EXPECT_EQ(retained.styleAtSegment(1).linePattern, 0x1111u);
    EXPECT_FLOAT_EQ(retained.styleAtSegment(3).widthScale, 2.0f);
    EXPECT_TRUE(retained.hasAuthoredRasterStyle());
    std::vector<std::pair<size_t, size_t>> ranges;
    ASSERT_TRUE(retained.forEachStyleRange(2, 2,
        [&](size_t first, size_t count, const Obol::WireStyle&) {
            ranges.emplace_back(first, count); return true;
        }));
    ASSERT_EQ(ranges.size(), 2u);
    EXPECT_EQ(ranges[0], std::make_pair(size_t(2), size_t(1)));
    EXPECT_EQ(ranges[1], std::make_pair(size_t(3), size_t(1)));
    size_t visits = 0;
    EXPECT_FALSE(retained.forEachStyleRange(0, 4,
        [&](size_t, size_t, const Obol::WireStyle&) {
            ++visits;
            return false;
        }));
    EXPECT_EQ(visits, 1u);
    const auto run = [](size_t first, float width) {
        Obol::WireStyle style;
        style.widthScale = width;
        return Obol::WireStyleRun{first, style};
    };
    size_t invalidCase = 0;
    for (const auto& invalid : std::vector<std::vector<Obol::WireStyleRun>>{
            {run(4, 2)}, {run(2, 2), run(1, 3)},
            {run(1, 2), run(1, 3)}, {run(0, 0)}, {run(0, -1)},
            {run(0, std::numeric_limits<float>::infinity())},
            {run(0, std::numeric_limits<float>::quiet_NaN())}}) {
        builder.wire->styleRuns = invalid;
        const auto rejected = Obol::cadAdmitPartGeometry(builder);
        EXPECT_FALSE(rejected);
        EXPECT_EQ(rejected.validation.error,
            invalidCase < 3 ? Obol::CadGeometryError::InvalidWireStyle :
                Obol::CadGeometryError::InvalidWireWidth);
        ++invalidCase;
    }

    builder.wire = wire;
    builder.wire->styleRuns[0].style.color[0] = 1.5f;
    EXPECT_EQ(Obol::cadAdmitPartGeometry(builder).validation.error,
        Obol::CadGeometryError::InvalidWireStyle);
    builder.wire = wire;
    builder.wire->styleRuns[0].style.linePatternFactor = 0;
    EXPECT_EQ(Obol::cadAdmitPartGeometry(builder).validation.error,
        Obol::CadGeometryError::InvalidWireStyle);
}

TEST(CadFillStyles, AdmissionAndClippedRuns)
{
    Obol::PartGeometryBuilder builder;
    Obol::TriMesh mesh;
    mesh.positions = {SbVec3f(0, 0, 0), SbVec3f(1, 0, 0),
        SbVec3f(0, 1, 0)};
    mesh.indices = {0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2};
    mesh.bounds = SbBox3f(SbVec3f(0, 0, 0), SbVec3f(1, 1, 0));
    Obol::FillStyle red;
    red.colorValid = true;
    red.color = SbColor4f(1, 0, 0, 0.5f);
    Obol::FillStyle mask;
    mask.backgroundMask = true;
    mesh.styleRuns = {{1, red}, {2, mask}, {3, Obol::FillStyle()}};
    builder.shaded = mesh;
    builder.shadedIsFill = true;
    auto admitted = Obol::cadAdmitPartGeometry(builder);
    ASSERT_TRUE(admitted);
    const auto& retained = *admitted.geometry.get()->shaded;
    EXPECT_FALSE(retained.styleAtTriangle(0).colorValid);
    EXPECT_EQ(retained.styleAtTriangle(1).color, red.color);
    EXPECT_TRUE(retained.styleAtTriangle(2).backgroundMask);
    EXPECT_FALSE(retained.styleAtTriangle(2).colorValid);
    EXPECT_FALSE(retained.styleAtTriangle(3).colorValid);
    std::vector<std::pair<size_t, size_t>> ranges;
    ASSERT_TRUE(retained.forEachStyleRange(2, 2,
        [&](size_t first, size_t count, const Obol::FillStyle&) {
            ranges.emplace_back(first, count);
            return true;
        }));
    ASSERT_EQ(ranges.size(), 2u);
    EXPECT_EQ(ranges[0], std::make_pair(size_t(2), size_t(1)));
    EXPECT_EQ(ranges[1], std::make_pair(size_t(3), size_t(1)));

    builder.shaded->styleRuns = {{4, red}};
    EXPECT_EQ(Obol::cadAdmitPartGeometry(builder).validation.error,
        Obol::CadGeometryError::InvalidTriangleStyle);
    builder.shaded->styleRuns = {{1, red}, {1, Obol::FillStyle()}};
    EXPECT_EQ(Obol::cadAdmitPartGeometry(builder).validation.error,
        Obol::CadGeometryError::InvalidTriangleStyle);
    builder.shaded->styleRuns = {{0, red}};
    builder.shaded->styleRuns[0].style.color[3] = -0.1f;
    EXPECT_EQ(Obol::cadAdmitPartGeometry(builder).validation.error,
        Obol::CadGeometryError::InvalidTriangleStyle);
    builder.shaded->styleRuns = {{0, red}};
    builder.shaded->styleRuns[0].style.backgroundMask = true;
    EXPECT_EQ(Obol::cadAdmitPartGeometry(builder).validation.error,
        Obol::CadGeometryError::InvalidTriangleStyle);
    builder.shaded = mesh;
    builder.shadedIsFill = false;
    EXPECT_EQ(Obol::cadAdmitPartGeometry(builder).validation.error,
        Obol::CadGeometryError::InvalidTriangleStyle);
    builder.shadedIsFill = true;
    builder.shaded->progressiveCuts.push_back(Obol::ProgressiveTriangleCut());
    EXPECT_EQ(Obol::cadAdmitPartGeometry(builder).validation.error,
        Obol::CadGeometryError::InvalidTriangleStyle);
}

TEST(CadInstanceRecords, ValidatesCornerUvsAndRgbImages)
{
    Obol::PartGeometryBuilder geometry;
    Obol::TriMesh mesh;
    mesh.positions = {SbVec3f(0,0,0), SbVec3f(1,0,0), SbVec3f(1,1,0), SbVec3f(0,1,0)};
    mesh.indices = {0,1,2, 0,2,3};
    for (const auto &position : mesh.positions) mesh.bounds.extendBy(position);
    mesh.texCoords = {SbVec2f(0,0), SbVec2f(0,1), SbVec2f(0,1),
                     SbVec2f(1,0), SbVec2f(1,1), SbVec2f(1,0)};
    geometry.shaded = mesh;
    EXPECT_TRUE(Obol::cadAdmitPartGeometry(geometry));
    geometry.shaded->texCoords.pop_back();
    EXPECT_EQ(Obol::cadAdmitPartGeometry(geometry).validation.error,
        Obol::CadGeometryError::InvalidAttributeCount);
    geometry.shaded = mesh;
    geometry.shaded->texCoords[0][0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(Obol::cadAdmitPartGeometry(geometry).validation.error,
        Obol::CadGeometryError::NonFiniteValue);

    auto image = std::make_shared<Obol::TextureImage>();
    image->width = image->height = 1;
    image->pixels = {255, 0, 0};
    Obol::InstanceRecord record;
    record.part = Obol::CadIdBuilder::partId("texture-part");
    record.style.texture = image;
    const auto instance = Obol::CadIdBuilder::instanceId("texture-instance");
    EXPECT_TRUE(Obol::cadValidateInstanceRecord(instance, record));
    image->pixels.pop_back();
    EXPECT_EQ(Obol::cadValidateInstanceRecord(instance, record).error,
        Obol::CadSceneError::InvalidStyle);
    image->width = 0;
    EXPECT_EQ(Obol::cadValidateInstanceRecord(instance, record).error,
        Obol::CadSceneError::InvalidStyle);
}
