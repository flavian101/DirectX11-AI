#include "WorldGroundSource.h"
#include "HeightSample.h"
#include <algorithm>
#include <cmath>

RasterHeightSource::RasterHeightSource(std::shared_ptr<const HeightRaster> raster, float lowestY, float relief, float edgeFadeMetres)
    : raster_(std::move(raster)), lowestY_(lowestY), relief_((std::max)(relief, 1e-3f)), edgeFade_((std::max)(edgeFadeMetres, 0.0f))
{
}

float RasterHeightSource::Height01(double worldX, double worldZ) const
{
    if (!raster_) return 0.0f;
    double metres = SampleHeightMirrored(*raster_, worldX, worldZ);
    if (edgeFade_ > 0.0f) {
        const double outside = DistanceOutsideRaster(*raster_, worldX, worldZ);
        if (outside > 0.0) {
            const double t = (std::min)(outside / static_cast<double>(edgeFade_), 1.0);
            const double smooth = t * t * (3.0 - 2.0 * t);   // leaves the edge level, arrives level
            metres += (static_cast<double>(lowestY_) - metres) * smooth;
        }
    }
    return std::clamp(static_cast<float>((metres - static_cast<double>(lowestY_)) / static_cast<double>(relief_)), 0.0f, 1.0f);
}

double DistanceOutsideRaster(const HeightRaster& raster, double worldX, double worldZ)
{
    if (!raster.IsValid()) return 0.0;
    const double dx = (std::max)({ raster.originX - worldX, 0.0, worldX - (raster.originX + raster.SizeX()) });
    const double dz = (std::max)({ raster.originZ - worldZ, 0.0, worldZ - (raster.originZ + raster.SizeZ()) });
    return std::sqrt(dx * dx + dz * dz);
}

double PictureOverhangMetres(const WorldGridSettings& grid, const WorldBounds& bounds, const HeightRaster& raster)
{
    if (!bounds.bounded || !raster.IsValid()) return 0.0;
    const double tile = grid.TileSize();
    const double worldMinX = bounds.minX * tile, worldMaxX = (bounds.maxX + 1) * tile;
    const double worldMinZ = bounds.minZ * tile, worldMaxZ = (bounds.maxZ + 1) * tile;
    const double gap = (std::max)({ raster.originX - worldMinX, worldMaxX - (raster.originX + raster.SizeX()),
                                    raster.originZ - worldMinZ, worldMaxZ - (raster.originZ + raster.SizeZ()), 0.0 });
    return gap < 1e-6 ? 0.0 : gap;
}

double PictureCoveredShare(const WorldGridSettings& grid, const WorldBounds& bounds, const HeightRaster& raster)
{
    if (!bounds.bounded || !raster.IsValid()) return 1.0;
    const double tile = grid.TileSize();
    const double worldArea = (bounds.TilesAcrossX() * tile) * (bounds.TilesAcrossZ() * tile);
    if (!(worldArea > 0.0)) return 1.0;
    return (std::min)(1.0, (raster.SizeX() * raster.SizeZ()) / worldArea);
}

DetailedHeightSource::DetailedHeightSource(std::shared_ptr<const WorldHeightSource> base, const HeightDetailSettings& detail, float relief)
    : base_(std::move(base)), detail_(detail), relief_((std::max)(relief, 1e-3f))
{
    detail_.Clamp();
}

float DetailedHeightSource::Height01(double worldX, double worldZ) const
{
    if (!base_) return 0.0f;
    const float ground = base_->Height01(worldX, worldZ);
    if (detail_.IsIdentity()) return ground;
    const double bump = DetailMetres(detail_, worldX, worldZ) / static_cast<double>(relief_);
    return std::clamp(static_cast<float>(static_cast<double>(ground) + bump), 0.0f, 1.0f);
}

bool ImportWorldRaster(const std::string& path, const HeightImportSettings& settings, double cellMetres, double centreX, double centreZ,
                       std::shared_ptr<const HeightRaster>& raster, WorldPictureInfo& info, std::string& error)
{
    info = WorldPictureInfo{};
    HeightPicture picture;
    if (!LoadHeightPicture(path, picture, error)) return false;
    HeightRaster imported;
    HeightImportInfo importInfo;
    if (!ImportHeightRaster(picture, settings, imported, &importInfo)) {
        error = "the picture could not be turned into ground";
        return false;
    }
    imported.originX = centreX - 0.5 * imported.SizeX();   // placed by its centre (H8)
    imported.originZ = centreZ - 0.5 * imported.SizeZ();
    info.valid = true;
    info.widthPixels = picture.width;
    info.heightPixels = picture.height;
    info.bits = picture.bits;
    info.metresPerPixel = imported.spacingX;
    info.stats = ComputeHeightStats(imported);
    info.shareBelowZero = FractionBelow(imported, 0.0f);
    info.flat = importInfo.flat;
    info.deterraced = picture.bits == 8 && settings.deterrace && !importInfo.flat;
    info.cellPixels = (cellMetres > 0.0 && imported.spacingX > 0.0) ? cellMetres / imported.spacingX : 0.0;
    raster = std::make_shared<const HeightRaster>(cellMetres > 0.0 ? ResampleToSpacing(imported, cellMetres) : std::move(imported));
    info.slopeAtCellDegrees = ComputeHeightStats(*raster).MeanSlopeDegrees();   // what the mesh really has: the picture's own slope is per pixel (finer, steeper)
    return true;
}
