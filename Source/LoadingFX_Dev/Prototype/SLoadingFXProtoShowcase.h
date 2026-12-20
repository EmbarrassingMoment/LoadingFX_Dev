// Copyright (c) 2026 Kurorekishi (EmbarrassingMoment).

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;

/**
 * Verification prototype only (not part of the LoadingFX plugin).
 * Fills the viewport with black (like the MoviePlayer loading screen) and draws every bundled spinner material
 * side by side at one large size, each through the plugin's own SLoadingFXSpinner, to review how they look.
 * With ShowReference the material contract's reference circle and square are drawn over each tile, to check
 * that the default footprints match.
 */
class SLoadingFXProtoShowcase : public SCompoundWidget
{
public:
	struct FTile
	{
		/** Not referenced by the widget: the caller keeps it alive. */
		UMaterialInterface* Material = nullptr;
		FString Caption;
		/** Width / height of the tile: 1 for spinners, wider for bar materials (drawn TileSize wide and TileSize / AspectRatio high). */
		float AspectRatio = 1.0f;
	};

	SLATE_BEGIN_ARGS(SLoadingFXProtoShowcase)
		: _TileSize(256.0f)
		, _ShowReference(false)
		, _Plain(false)
	{}
		SLATE_ARGUMENT(TArray<FTile>, Tiles)
		/** Width of each tile in Slate units (also its height for square tiles). */
		SLATE_ARGUMENT(float, TileSize)
		/** Overlay the reference circle (ring layouts) and square (grid layouts) of the material contract. */
		SLATE_ARGUMENT(bool, ShowReference)
		/** Draw the materials straight on black, without the tile backing and the captions (for recordings to composite). */
		SLATE_ARGUMENT(bool, Plain)
		/** Instances whose Progress runs from 0 to 1 over and over. Not referenced by the widget: the caller keeps them alive. */
		SLATE_ARGUMENT(TArray<UMaterialInstanceDynamic*>, ProgressMaterials)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};
