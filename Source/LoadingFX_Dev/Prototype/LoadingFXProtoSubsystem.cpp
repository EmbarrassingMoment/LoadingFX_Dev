// Copyright (c) 2026 Kurorekishi (EmbarrassingMoment).

#include "LoadingFXProtoSubsystem.h"

#include "SLoadingFXProtoGallery.h"
#include "SLoadingFXProtoOverlay.h"
#include "SLoadingFXProtoShowcase.h"

#include "LoadingFXIconSubsystem.h"
#include "LoadingFXLoadAssetsAsyncAction.h"
#include "LoadingFXLoaderSubsystem.h"
#include "LoadingFXProgressBar.h"
#include "LoadingFXSettings.h"
#include "LoadingFXSpinner.h"

#include "Algo/Count.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/Button.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "ImageUtils.h"
#include "Kismet/GameplayStatics.h"
#include "MaterialShared.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "MoviePlayer.h"
#include "PipelineStateCache.h"
#include "PSOPrecacheValidation.h"
#include "RHICommandList.h"
#include "RHIFeatureLevel.h"
#include "Rendering/SlateRenderer.h"
#include "Runtime/Launch/Resources/Version.h"
#include "TimerManager.h"
#include "UnrealClient.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
#include "Slate/SlateViewportProvider.h"
#endif

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogLoadingFXProto, Log, All);

/** The frames LFXProto.IconTravel cold saw: when each was presented, the icon's pixels in its corner, and the background. */
struct FLoadingFXProtoIconFrameProbe
{
	/**
	 * The icon's default place: the bottom right corner, 32 px padding and 64 px size before DPI scaling. Up to a DPI
	 * scale of 1.33 (1440 px high) the corner's top left pixel is background, so it gives the background color.
	 */
	static constexpr int32 CornerSize = 128;
	/** Fewer pixels than this that differ from the background count as a frame without the icon. */
	static constexpr int32 MinIconPixels = 16;

	struct FFrame
	{
		double Seconds = 0.0;
		int32 IconPixels = 0;
		FColor Background;
	};

	FCriticalSection Lock;
	TArray<FFrame> Frames;

	/** Set before the probe is bound. The first frame presented from then on is read back whole (0 = none). */
	double SaveFrameAtSeconds = 0.0;
	TArray<FColor> SavedFrame;
	FIntPoint SavedFrameSize = FIntPoint::ZeroValue;

	/** Render thread, right before present. The synchronous readback stalls the GPU, which a test can afford. */
	void Sample(FRHITexture* BackBuffer)
	{
		if (!BackBuffer)
		{
			return;
		}
		const FIntPoint Size = BackBuffer->GetSizeXY();
		const int32 Corner = FMath::Min3(CornerSize, Size.X, Size.Y);
		TArray<FColor> Pixels;
		FRHICommandListImmediate::Get().ReadSurfaceData(BackBuffer, FIntRect(Size.X - Corner, Size.Y - Corner, Size.X, Size.Y), Pixels, FReadSurfaceDataFlags());
		const FColor Background = Pixels.Num() > 0 ? Pixels[0] : FColor::Black;
		const int32 IconPixels = Algo::CountIf(Pixels, [Background](const FColor& Pixel)
		{
			return FMath::Max3(FMath::Abs(Pixel.R - Background.R), FMath::Abs(Pixel.G - Background.G), FMath::Abs(Pixel.B - Background.B)) > 64;
		});

		const double Seconds = FPlatformTime::Seconds();
		FScopeLock ScopeLock(&Lock);
		Frames.Add({ Seconds, IconPixels, Background });
		if (SaveFrameAtSeconds > 0.0 && Seconds >= SaveFrameAtSeconds && SavedFrame.IsEmpty())
		{
			FRHICommandListImmediate::Get().ReadSurfaceData(BackBuffer, FIntRect(FIntPoint::ZeroValue, Size), SavedFrame, FReadSurfaceDataFlags());
			SavedFrameSize = Size;
		}
	}

	/** Game thread. The back buffer's alpha means nothing, so the file is written opaque. */
	bool WriteSavedFrame(const FString& Filename)
	{
		FScopeLock ScopeLock(&Lock);
		if (SavedFrame.IsEmpty())
		{
			return false;
		}
		for (FColor& Pixel : SavedFrame)
		{
			Pixel.A = 255;
		}
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(SavedFrameSize.X, SavedFrameSize.Y, TArrayView64<const FColor>(SavedFrame.GetData(), SavedFrame.Num()), Png);
		return FFileHelper::SaveArrayToFile(Png, *Filename);
	}
};

namespace LoadingFXProto
{
	/** Runs an action on the next mouse press Slate receives, at the point of a real click's input routing. */
	class FRunOnMousePress : public IInputProcessor
	{
	public:
		explicit FRunOnMousePress(TFunction<void()> InAction)
			: Action(MoveTemp(InAction))
		{
		}

		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
		{
		}

		virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
		{
			if (Action)
			{
				const TFunction<void()> Run = MoveTemp(Action);
				Action = nullptr;
				Run();
				return true;
			}
			return false;
		}

	private:
		TFunction<void()> Action;
	};

	/** Runs an action once from its Tick, inside FSlateApplication::Tick, where a UMG widget's Event Tick runs. */
	class SRunInTick : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SRunInTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, TFunction<void()> InAction)
		{
			Action = MoveTemp(InAction);
		}

		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
			if (Action)
			{
				const TFunction<void()> Run = MoveTemp(Action);
				Action = nullptr;
				Run();
			}
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			return LayerId;
		}

		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
		{
			return FVector2D(1.0, 1.0);
		}

	private:
		TFunction<void()> Action;
	};

	struct FMaterialEntry
	{
		const TCHAR* Path;
		const TCHAR* Caption;
	};

	// DotRing (GameTime) is the same material with the Time node's Ignore Pause off, for an A/B comparison.
	static const FMaterialEntry MaterialEntries[] =
	{
		{ TEXT("/LoadingFX/Materials/M_LoadingDotRing.M_LoadingDotRing"), TEXT("DotRing (RealTime)") },
		{ TEXT("/Game/Prototype/M_LoadingDotRing_GameTime.M_LoadingDotRing_GameTime"), TEXT("DotRing (GameTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingDotGrid.M_LoadingDotGrid"), TEXT("DotGrid (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingBoxes.M_LoadingBoxes"), TEXT("Boxes (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingSpokes.M_LoadingSpokes"), TEXT("Spokes (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingArc.M_LoadingArc"), TEXT("Arc (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingComet.M_LoadingComet"), TEXT("Comet (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingDotRow.M_LoadingDotRow"), TEXT("DotRow (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingDualArc.M_LoadingDualArc"), TEXT("DualArc (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingSegments.M_LoadingSegments"), TEXT("Segments (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingTimer.M_LoadingTimer"), TEXT("Timer (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingHourglass.M_LoadingHourglass"), TEXT("Hourglass (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingBounce.M_LoadingBounce"), TEXT("Bounce (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingRipple.M_LoadingRipple"), TEXT("Ripple (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingEqualizer.M_LoadingEqualizer"), TEXT("Equalizer (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingGooey.M_LoadingGooey"), TEXT("Gooey (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingMorph.M_LoadingMorph"), TEXT("Morph (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingBarSlide.M_LoadingBarSlide"), TEXT("BarSlide (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingBarStripes.M_LoadingBarStripes"), TEXT("BarStripes (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingBarFill.M_LoadingBarFill"), TEXT("BarFill (RealTime, Progress 0.65)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingLine.M_LoadingLine"), TEXT("Line (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingChase.M_LoadingChase"), TEXT("Chase (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingHeartbeat.M_LoadingHeartbeat"), TEXT("Heartbeat (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingRadar.M_LoadingRadar"), TEXT("Radar (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingDotWave.M_LoadingDotWave"), TEXT("DotWave (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingRoll.M_LoadingRoll"), TEXT("Roll (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingHoneycomb.M_LoadingHoneycomb"), TEXT("Honeycomb (RealTime)") },
		{ TEXT("/LoadingFX/Materials/M_LoadingRingFill.M_LoadingRingFill"), TEXT("RingFill (RealTime, Progress 0.65)") },
	};

	/** The bar materials span the widget, so the showcase and the progress bar test draw them wide. */
	bool IsBarMaterial(const UMaterialInterface* Material)
	{
		const FString Name = Material ? Material->GetName() : FString();
		return Name.StartsWith(TEXT("M_LoadingBar"));
	}
	constexpr float BarAspectRatio = 4.0f;

	static const TCHAR* const TravelTestMap = TEXT("/Engine/Maps/Entry");
	constexpr int32 ViewportOverlayZOrder = 10000;

	/** LFXProto.Preload compares the icon material with this one, which nothing loads before the test does. */
	static const TCHAR* const PreloadControlMaterialPath = TEXT("/LoadingFX/Materials/M_LoadingArc.M_LoadingArc");

	void RequestScreenshot(const TCHAR* Context, const TCHAR* Name)
	{
		const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots") / Name);
		FScreenshotRequest::RequestScreenshot(Filename, /*bInShowUI*/ true, /*bAddUniqueSuffix*/ false);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[%s] screenshot requested: %s"), Context, *Filename);
	}

	/**
	 * Logs the compile state of every graphics PSO that loading the material asked to precache. PSO precaching is
	 * compiled out of editor builds (PipelineStateCache::IsPSOPrecachingEnabled), so this needs a packaged build.
	 */
	void LogPSOPrecacheState(const TCHAR* Context, const UMaterialInterface* Material)
	{
		if (!Material)
		{
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] %s no material"), Context);
			return;
		}

#if PSO_PRECACHING_TRACKING
		if (!PipelineStateCache::IsPSOPrecachingEnabled())
		{
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] %s %s: PSO precaching is off (r.PSOPrecaching=0, or not supported by this RHI)"), Context, *Material->GetName());
			return;
		}

		const FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIFeatureLevel);
		if (!Resource)
		{
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] %s %s: no material resource for the current feature level"), Context, *Material->GetName());
			return;
		}

		const TArray<FMaterialPSOPrecacheRequestID> RequestIDs = Resource->GetMaterialPSOPrecacheRequestIDs();
		int32 NumPSOs = 0;
		int32 NumComplete = 0;
		int32 NumActive = 0;
		int32 NumMissed = 0;
		int32 NumOther = 0;
		for (const FMaterialPSOPrecacheRequestID RequestID : RequestIDs)
		{
			for (const FPSOPrecacheData& Data : GetMaterialPSOPrecacheData(RequestID))
			{
				if (Data.Type != FPSOPrecacheData::EType::Graphics)
				{
					continue;
				}
				++NumPSOs;
				switch (PipelineStateCache::CheckPipelineStateInCache(Data.GraphicsPSOInitializer))
				{
				case EPSOPrecacheResult::Complete: ++NumComplete; break;
				case EPSOPrecacheResult::Active:   ++NumActive;   break;
				case EPSOPrecacheResult::Missed:   ++NumMissed;   break;
				default:                           ++NumOther;    break;
				}
			}
		}
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] %s %s: %d PSO precache request(s), %d graphics PSO(s): %d compiled, %d still compiling, %d not requested, %d other (%u precache compiles in flight overall)"),
			Context, *Material->GetName(), RequestIDs.Num(), NumPSOs, NumComplete, NumActive, NumMissed, NumOther, PipelineStateCache::NumActivePrecacheRequests());
#else
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] %s %s: PSO precaching is compiled out of editor builds; run the packaged build to see PSO states"), Context, *Material->GetName());
#endif
	}

	/** Acquires with IconShowDelay at 0 for this one request, so the icon shows at once (as the preload checks expect). */
	FLoadingFXIconHandle AcquireWithoutShowDelay(ULoadingFXIconSubsystem& IconSubsystem, FName Reason)
	{
		ULoadingFXSettings* Settings = GetMutableDefault<ULoadingFXSettings>();
		const float SavedShowDelay = Settings->IconShowDelay;
		Settings->IconShowDelay = 0.0f;
		const FLoadingFXIconHandle Handle = IconSubsystem.Acquire(Reason);
		Settings->IconShowDelay = SavedShowDelay;
		return Handle;
	}

	/**
	 * LFXProto.Loader: runs Call with IconShowDelay and IconMinimumDisplayTime at 0 and a listener of the loading icon's
	 * show event that releases every load, as the steps of issue #32 do. The Bridge's Acquire then shows the icon, and
	 * the load is released, inside the load call.
	 */
	void CallWithLoadsReleasedOnIconShow(ULoadingFXIconSubsystem& IconSubsystem, ULoadingFXLoaderSubsystem& Loader, TFunctionRef<void()> Call)
	{
		ULoadingFXSettings* Settings = GetMutableDefault<ULoadingFXSettings>();
		const float SavedShowDelay = Settings->IconShowDelay;
		const float SavedMinimumDisplayTime = Settings->IconMinimumDisplayTime;
		Settings->IconShowDelay = 0.0f;
		Settings->IconMinimumDisplayTime = 0.0f;

		bool bReleased = false;
		const FDelegateHandle ListenerHandle = IconSubsystem.OnVisibilityChangedNative.AddLambda([&Loader, &bReleased](bool bVisible)
		{
			if (bVisible && !bReleased)
			{
				bReleased = true;
				UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   the icon appeared inside the load call: releasing every load"));
				Loader.ReleaseAll();
			}
		});
		Call();
		IconSubsystem.OnVisibilityChangedNative.Remove(ListenerHandle);

		Settings->IconShowDelay = SavedShowDelay;
		Settings->IconMinimumDisplayTime = SavedMinimumDisplayTime;
	}

	/** LFXProto.EventOrder: IconShowDelay and IconMinimumDisplayTime at 0 for its lifetime, so Acquire shows and the last release hides at once. */
	struct FScopedNoIconDelays
	{
		FScopedNoIconDelays()
			: Settings(GetMutableDefault<ULoadingFXSettings>())
			, SavedShowDelay(Settings->IconShowDelay)
			, SavedMinimumDisplayTime(Settings->IconMinimumDisplayTime)
		{
			Settings->IconShowDelay = 0.0f;
			Settings->IconMinimumDisplayTime = 0.0f;
		}

		~FScopedNoIconDelays()
		{
			Settings->IconShowDelay = SavedShowDelay;
			Settings->IconMinimumDisplayTime = SavedMinimumDisplayTime;
		}

		ULoadingFXSettings* Settings;
		float SavedShowDelay;
		float SavedMinimumDisplayTime;
	};

	/** LFXProto.Loader: a bundled material by name. The test expects them not to be loaded yet (M_LoadingDotRing is the preloaded icon). */
	FSoftObjectPath LoaderMaterial(const TCHAR* Name)
	{
		return FSoftObjectPath(FString::Printf(TEXT("/LoadingFX/Materials/%s.%s"), Name, Name));
	}

	static const TCHAR* const LoaderMissingPath = TEXT("/LoadingFX/Materials/M_LoadingMissing.M_LoadingMissing");
	static const TCHAR* const LoaderBlueprintClassPath = TEXT("/Engine/EngineSky/BP_Sky_Sphere.BP_Sky_Sphere_C");

	template <typename ObjectType>
	FString DescribeObjects(const TArray<ObjectType*>& Objects)
	{
		FString Text;
		for (const ObjectType* Object : Objects)
		{
			Text += Text.IsEmpty() ? TEXT("") : TEXT(", ");
			Text += Object ? Object->GetName() : FString(TEXT("null"));
		}
		return Text.IsEmpty() ? FString(TEXT("(none)")) : Text;
	}

	int32 CountAlive(const TArray<TWeakObjectPtr<UObject>>& Objects)
	{
		return Algo::CountIf(Objects, [](const TWeakObjectPtr<UObject>& Object) { return Object.IsValid(); });
	}

	/**
	 * Clicks the middle of Widget through FSlateApplication, the same route as a real click from the hit test on, and returns
	 * whether the down and up events were handled. The game viewport captures the mouse in game input mode, which would take
	 * the events instead, so that is released first. SButton clicks only while hovered, which a mouse move over it sets, and
	 * only with the mouse capture its press asked for, which Slate ignores while the application is not the active one (a
	 * game started from a script often opens behind the active window): device input is allowed for the click.
	 */
	bool SynthesizeClick(const SWidget& Widget, FVector2D& OutPosition)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const bool bHandledInputWhenNotActive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
		Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
		ON_SCOPE_EXIT
		{
			Slate.SetHandleDeviceInputWhenApplicationNotActive(bHandledInputWhenNotActive);
		};
		OutPosition = FVector2D(Widget.GetTickSpaceGeometry().GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5)));
		Slate.ReleaseAllPointerCapture();
		const FPointerEvent Move(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, OutPosition, OutPosition - FVector2D(1.0, 1.0),
			TSet<FKey>(), EKeys::Invalid, 0.0f, FModifierKeysState());
		Slate.ProcessMouseMoveEvent(Move);
		const FPointerEvent Down(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, OutPosition, OutPosition,
			TSet<FKey>({ EKeys::LeftMouseButton }), EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		const FPointerEvent Up(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, OutPosition, OutPosition,
			TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		const bool bDownHandled = Slate.ProcessMouseButtonDownEvent(nullptr, Down);
		const bool bUpHandled = Slate.ProcessMouseButtonUpEvent(Up);
		return bDownHandled && bUpHandled;
	}

	/** The type of the widget that has the keyboard user's focus, marked when it is Expected. */
	FString DescribeFocus(const TSharedPtr<SWidget>& Expected)
	{
		const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (!Focused.IsValid())
		{
			return TEXT("nothing");
		}
		return Focused->GetTypeAsString() + (Focused == Expected ? TEXT(" (the button)") : TEXT(""));
	}

	/** Number of widgets of the given type (the name SNew was given) in Root's tree, Root included. */
	int32 CountWidgetsOfType(const TSharedRef<SWidget>& Root, FName Type)
	{
		int32 Count = Root->GetType() == Type ? 1 : 0;
		if (FChildren* Children = Root->GetAllChildren())
		{
			for (int32 Index = 0; Index < Children->Num(); ++Index)
			{
				Count += CountWidgetsOfType(Children->GetChildAt(Index), Type);
			}
		}
		return Count;
	}

	ULoadingFXProtoSubsystem* FindSubsystem(const UWorld* World)
	{
		const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		return GameInstance ? GameInstance->GetSubsystem<ULoadingFXProtoSubsystem>() : nullptr;
	}

	float ParseFloatArg(const TArray<FString>& Args, int32 Index, float Default)
	{
		return Args.IsValidIndex(Index) ? FCString::Atof(*Args[Index]) : Default;
	}

	static FAutoConsoleCommandWithWorldAndArgs OverlayCommand(
		TEXT("LFXProto.Overlay"),
		TEXT("Verification prototype: toggle the spinner overlay in the game viewport."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->ToggleViewportOverlay();
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs BlockCommand(
		TEXT("LFXProto.Block"),
		TEXT("Verification prototype: block the game thread under MoviePlayer. Args: [Seconds=5] [GC=0] [StartDelay=0]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World);
			if (!Subsystem)
			{
				return;
			}

			const float Seconds = ParseFloatArg(Args, 0, 5.0f);
			const bool bCollectGarbage = ParseFloatArg(Args, 1, 0.0f) != 0.0f;
			const float StartDelay = ParseFloatArg(Args, 2, 0.0f);
			if (StartDelay <= 0.0f)
			{
				Subsystem->RunBlockTest(Seconds, bCollectGarbage);
				return;
			}

			// A start delay leaves time to set up an external capture before the game thread blocks.
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Subsystem,
				[Subsystem, Seconds, bCollectGarbage](float)
				{
					Subsystem->RunBlockTest(Seconds, bCollectGarbage);
					return false;
				}), StartDelay);
		}));

	static FAutoConsoleCommandWithWorldAndArgs TravelCommand(
		TEXT("LFXProto.Travel"),
		TEXT("Verification prototype: OpenLevel with the overlay as loading screen. Args: [Map=/Engine/Maps/Entry] [ExtraSeconds=3]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunTravelTest(Args.IsValidIndex(0) ? Args[0] : FString(TravelTestMap), ParseFloatArg(Args, 1, 3.0f));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs RunAllCommand(
		TEXT("LFXProto.RunAll"),
		TEXT("Verification prototype: run every case in order. Pass 'quit' to exit when done."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunAll(Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs GalleryCommand(
		TEXT("LFXProto.Gallery"),
		TEXT("Verification prototype: toggle the material contract gallery. Pass 'shot' to save screenshots, 'quit' to exit afterwards."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunGallery(Args.Contains(TEXT("shot")), Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs IconTravelCommand(
		TEXT("LFXProto.IconTravel"),
		TEXT("Verification prototype: exercise ULoadingFXIconSubsystem (acquire, owner auto-release, OpenLevel under the icon, release). 'cold' acquires in the same frame as OpenLevel; 'bg' sets a test LoadingScreenBackgroundColor for the run; 'shot' with 'cold' saves a loading screen frame. Args: [Map=/Engine/Maps/Entry] [ExtraSeconds=4] [cold] [bg] [shot] [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunIconTravelTest(Args.IsValidIndex(0) ? Args[0] : FString(TravelTestMap), ParseFloatArg(Args, 1, 4.0f),
					Args.Contains(TEXT("cold")), Args.Contains(TEXT("bg")), Args.Contains(TEXT("shot")), Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs UmgSpinnerCommand(
		TEXT("LFXProto.UmgSpinner"),
		TEXT("Verification prototype: toggle a row of ULoadingFXSpinner UMG widgets (project default, explicit material + tint, dynamic parameters, opacity, non-square). 'shot' saves a screenshot, 'quit' exits afterwards."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunUmgSpinnerTest(Args.Contains(TEXT("shot")), Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs ShowcaseCommand(
		TEXT("LFXProto.Showcase"),
		TEXT("Verification prototype: toggle a full-screen showcase of every bundled spinner material on black. Args: [Size=256] [ref] [spinners|bars] [only=Name+...] [plain] [progress] [shot] [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				// The size is the only numeric argument; the words can come in any order.
				float TileSize = 256.0f;
				TArray<FString> OnlyNames;
				for (const FString& Arg : Args)
				{
					if (Arg.IsNumeric())
					{
						TileSize = FCString::Atof(*Arg);
					}
					else if (Arg.StartsWith(TEXT("only=")))
					{
						// '+' rather than ',': -ExecCmds splits its commands at commas.
						Arg.RightChop(5).ParseIntoArray(OnlyNames, TEXT("+"));
					}
				}
				const ELoadingFXProtoShowcaseSet Set = Args.Contains(TEXT("spinners")) ? ELoadingFXProtoShowcaseSet::Spinners
					: Args.Contains(TEXT("bars")) ? ELoadingFXProtoShowcaseSet::Bars
					: ELoadingFXProtoShowcaseSet::All;
				Subsystem->RunShowcase(TileSize, Args.Contains(TEXT("ref")), Set, OnlyNames, Args.Contains(TEXT("plain")), Args.Contains(TEXT("progress")),
					Args.Contains(TEXT("shot")), Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs ProgressBarCommand(
		TEXT("LFXProto.ProgressBar"),
		TEXT("Verification prototype: show ULoadingFXProgressBar widgets (loader-driven, smoothing, hairline values, tint, bar materials, ring). Args: [shot] [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunProgressBarTest(Args.Contains(TEXT("shot")), Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs PreloadCommand(
		TEXT("LFXProto.Preload"),
		TEXT("Verification prototype: check the icon material preload (in memory before Acquire, no sync load, PSOs precached in packaged builds). Args: [shot] [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunPreloadTest(Args.Contains(TEXT("shot")), Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs MinDisplayCommand(
		TEXT("LFXProto.MinDisplay"),
		TEXT("Verification prototype: check the loading icon's minimum display time (short request, re-acquire while held, long request, ReleaseAll, setting at 0). Args: [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunMinDisplayTest(Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs ShowDelayCommand(
		TEXT("LFXProto.ShowDelay"),
		TEXT("Verification prototype: check the loading icon's show delay (short and long requests, two requests, setting at 0, blocking loads within the delay). Args: [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunShowDelayTest(Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs LoaderCommand(
		TEXT("LFXProto.Loader"),
		TEXT("Verification prototype: check the asset loader and the Bridge (async and sync loads, retention, cancel, owner, the loading icon, the Blueprint entry points). Run it in a fresh process. Args: [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunLoaderTest(Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs BlockingSectionCommand(
		TEXT("LFXProto.BlockingSection"),
		TEXT("Verification prototype: check the blocking section through its Blueprint entry points (Begin / End, a missing End, nesting, a button's OnClicked). Args: [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunBlockingSectionTest(Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs RemoveAllWidgetsCommand(
		TEXT("LFXProto.RemoveAllWidgets"),
		TEXT("Verification prototype: check that the loading icon comes back after the Remove All Widgets node clears the viewport. Args: [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunRemoveAllWidgetsTest(Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs HandlesCommand(
		TEXT("LFXProto.Handles"),
		TEXT("Verification prototype: check that a handle stored by a callback of Release, in the variable being released, survives the Release (icon and loader). Args: [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunHandlesTest(Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs LoaderCallbacksCommand(
		TEXT("LFXProto.LoaderCallbacks"),
		TEXT("Verification prototype: check loads started, canceled and released from the asset loader's own callbacks and from the icon's show event. Args: [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunLoaderCallbacksTest(Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs EventOrderCommand(
		TEXT("LFXProto.EventOrder"),
		TEXT("Verification prototype: check that the loading icon's visibility events reach every listener in order when a listener shows or hides the icon inside one, and that listeners which never settle are stopped. Args: [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World))
			{
				Subsystem->RunEventOrderTest(Args.Contains(TEXT("quit")));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs ClickButtonCommand(
		TEXT("LFXProto.ClickButton"),
		TEXT("Verification prototype: click UMG buttons by name through FSlateApplication, one a second, log how long each OnClicked took and save a screenshot after the last. Args: Name[+Name...] [ShotDelay=1.5] [quit]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ULoadingFXProtoSubsystem* Subsystem = FindSubsystem(World);
			if (Subsystem && Args.IsValidIndex(0))
			{
				float ShotDelay = 1.5f;
				for (const FString& Arg : Args)
				{
					if (Arg.IsNumeric())
					{
						ShotDelay = FCString::Atof(*Arg);
					}
				}
				Subsystem->RunClickButton(Args[0], ShotDelay, Args.Contains(TEXT("quit")));
			}
		}));
}

bool ULoadingFXProtoSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

void ULoadingFXProtoSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// The icon subsystem starts its material preload in Initialize; initializing it first makes the early
	// Acquire below land while that load is in flight.
	ULoadingFXIconSubsystem* IconSubsystem = Collection.InitializeDependency<ULoadingFXIconSubsystem>();

	// Every sync load of the icon material's package is counted for LFXProto.Preload (expect none).
	IconPackageName = GetDefault<ULoadingFXSettings>()->LoadingIconMaterial.ToSoftObjectPath().GetLongPackageName();
	SyncLoadPackageHandle = FCoreDelegates::OnSyncLoadPackage.AddUObject(this, &ThisClass::HandleSyncLoadPackage);

	if (IconSubsystem && FParse::Param(FCommandLine::Get(), TEXT("LFXProtoEarlyAcquire")))
	{
		const UObject* IconMaterial = GetDefault<ULoadingFXSettings>()->LoadingIconMaterial.Get();
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] early Acquire during game instance init: icon material in memory=%d, game viewport=%d (expect 0, 0: the icon appears once the viewport exists, waiting for the preload if needed)"),
			IconMaterial ? 1 : 0, GetGameInstance()->GetGameViewportClient() ? 1 : 0);
		EarlyAcquireHandle = LoadingFXProto::AcquireWithoutShowDelay(*IconSubsystem, TEXT("LFXProto.EarlyAcquire"));
	}

	IGameMoviePlayer* MoviePlayer = GetMoviePlayer();
	if (MoviePlayer)
	{
		PrepareLoadingScreenHandle = MoviePlayer->OnPrepareLoadingScreen().AddUObject(this, &ThisClass::HandlePrepareLoadingScreen);
		MoviePlaybackStartedHandle = MoviePlayer->OnMoviePlaybackStarted().AddUObject(this, &ThisClass::HandleMoviePlaybackStarted);
	}
	PostLoadMapHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &ThisClass::HandlePostLoadMap);

	UE_LOG(LogLoadingFXProto, Display, TEXT("Initialized: MoviePlayer enabled=%d initialized=%d"),
		IsMoviePlayerEnabled() ? 1 : 0, (MoviePlayer && MoviePlayer->IsInitialized()) ? 1 : 0);
}

void ULoadingFXProtoSubsystem::LoadMaterials()
{
	if (bMaterialsLoaded)
	{
		return;
	}
	bMaterialsLoaded = true;

	for (const LoadingFXProto::FMaterialEntry& Entry : LoadingFXProto::MaterialEntries)
	{
		if (UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, Entry.Path))
		{
			Materials.Add(Material);
			MaterialCaptions.Add(Entry.Caption);
		}
		else
		{
			UE_LOG(LogLoadingFXProto, Warning, TEXT("Material not found: %s"), Entry.Path);
		}
	}
	UE_LOG(LogLoadingFXProto, Display, TEXT("Loaded %d prototype materials"), Materials.Num());
}

void ULoadingFXProtoSubsystem::Deinitialize()
{
	if (SequenceTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(SequenceTickerHandle);
		SequenceTickerHandle.Reset();
	}

	if (IGameMoviePlayer* MoviePlayer = GetMoviePlayer())
	{
		MoviePlayer->OnPrepareLoadingScreen().Remove(PrepareLoadingScreenHandle);
		MoviePlayer->OnMoviePlaybackStarted().Remove(MoviePlaybackStartedHandle);
	}
	FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(PostLoadMapHandle);
	FCoreDelegates::OnSyncLoadPackage.Remove(SyncLoadPackageHandle);
	StopIconFrameProbe();
	if (ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>())
	{
		Loader->OnLoadStartedNative.Remove(LoaderStartedHandle);
		Loader->OnLoadEndedNative.Remove(LoaderEndedHandle);
	}

	HideViewportOverlay();
	HideGallery();
	HideUmgSpinners();
	// The loader may already be deinitialized (it releases every load itself), so do not release through it.
	ProgressBarLoadHandle.Invalidate();
	HideProgressBars();
	HideShowcase();
	HideSectionButton();
	LoadingScreenOverlay.Reset();

	Super::Deinitialize();
}

void ULoadingFXProtoSubsystem::ToggleViewportOverlay()
{
	if (ViewportOverlay.IsValid())
	{
		HideViewportOverlay();
	}
	else
	{
		ShowViewportOverlay();
	}
}

void ULoadingFXProtoSubsystem::RunBlockTest(float Seconds, bool bCollectGarbage)
{
	const FString Label = FString::Printf(TEXT("Block %.1fs%s"), Seconds, bCollectGarbage ? TEXT(" + GC") : TEXT(""));
	LoadingScreenOverlay = MakeOverlay(Label);

	IGameMoviePlayer* MoviePlayer = GetMoviePlayer();
	bool bStarted = false;
	if (MoviePlayer && IsMoviePlayerEnabled())
	{
		FLoadingScreenAttributes Attributes;
		Attributes.WidgetLoadingScreen = LoadingScreenOverlay;
		Attributes.bAutoCompleteWhenLoadingCompletes = true;
		MoviePlayer->SetupLoadingScreen(Attributes);
		bStarted = MoviePlayer->PlayMovie();
	}
	UE_LOG(LogLoadingFXProto, Display, TEXT("[%s] start: PlayMovie=%s"), *Label, bStarted ? TEXT("true") : TEXT("false (MoviePlayer unavailable)"));

	const double StartSeconds = FPlatformTime::Seconds();
	SimulateBlockingWork(Seconds, bCollectGarbage);

	if (bStarted)
	{
		MoviePlayer->WaitForMovieToFinish();
	}
	LogOverlayStats(*Label, FPlatformTime::Seconds() - StartSeconds);
}

void ULoadingFXProtoSubsystem::RunTravelTest(const FString& MapName, float ExtraLoadSeconds)
{
	LoadingScreenOverlay.Reset();
	bTravelPending = true;
	TravelExtraLoadSeconds = ExtraLoadSeconds;
	TravelStartSeconds = FPlatformTime::Seconds();
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Travel] OpenLevel %s (+%.1fs simulated load)"), *MapName, ExtraLoadSeconds);
	OpenLevel(MapName);
}

void ULoadingFXProtoSubsystem::RunAll(bool bQuitWhenDone)
{
	const UWorld* World = GetWorld();
	const FString StartMap = World ? World->GetPackage()->GetName() : FString();

	SequenceSteps.Reset();
	SequenceSteps.Add({ 0.5f, [this]() { UE_LOG(LogLoadingFXProto, Display, TEXT("[RunAll] 1/6 viewport overlay (baseline)")); ShowViewportOverlay(); } });
	SequenceSteps.Add({ 3.0f, [this]() { UE_LOG(LogLoadingFXProto, Display, TEXT("[RunAll] 2/6 block")); RunBlockTest(4.0f, false); } });
	SequenceSteps.Add({ 2.0f, [this]() { UE_LOG(LogLoadingFXProto, Display, TEXT("[RunAll] 3/6 block + GC")); RunBlockTest(4.0f, true); } });
	SequenceSteps.Add({ 2.0f, [this]() { UE_LOG(LogLoadingFXProto, Display, TEXT("[RunAll] 4/6 travel test")); RunTravelTest(LoadingFXProto::TravelTestMap, 3.0f); } });
	SequenceSteps.Add({ 6.0f, [this, StartMap]()
	{
		// v1 behavior: the icon is visible when LoadMap starts, so the loading screen takes over automatically.
		UE_LOG(LogLoadingFXProto, Display, TEXT("[RunAll] 5/6 plain OpenLevel with the overlay visible (expect loading screen)"));
		LoadingScreenOverlay.Reset();
		TravelStartSeconds = FPlatformTime::Seconds();
		OpenLevel(StartMap);
	} });
	SequenceSteps.Add({ 5.0f, [this]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[RunAll] 6/6 plain OpenLevel with the overlay hidden (expect no loading screen)"));
		HideViewportOverlay();
		LoadingScreenOverlay.Reset();
		TravelStartSeconds = FPlatformTime::Seconds();
		OpenLevel(LoadingFXProto::TravelTestMap);
	} });
	SequenceSteps.Add({ 4.0f, [this, bQuitWhenDone]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[RunAll] finished"));
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("LFXProto.RunAll"));
		}
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::RunGallery(bool bTakeScreenshots, bool bQuitWhenDone)
{
	if (GalleryRoot.IsValid() && !bTakeScreenshots && !bQuitWhenDone)
	{
		HideGallery();
		return;
	}

	ShowGallery();
	if (!bTakeScreenshots && !bQuitWhenDone)
	{
		return;
	}

	// Two shots a moment apart: the animated materials should differ between them.
	auto RequestShot = [](const TCHAR* Name)
	{
		const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots") / Name);
		FScreenshotRequest::RequestScreenshot(Filename, /*bInShowUI*/ true, /*bAddUniqueSuffix*/ false);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Gallery] screenshot requested: %s"), *Filename);
	};

	SequenceSteps.Reset();
	if (bTakeScreenshots)
	{
		// The first delay leaves time for the materials' shaders to finish compiling.
		SequenceSteps.Add({ 4.0f, [RequestShot]() { RequestShot(TEXT("LFXProto_Gallery_A.png")); } });
		// The first capture can hitch for seconds; this empty step restarts the clock once it is through.
		SequenceSteps.Add({ 0.1f, []() {} });
		SequenceSteps.Add({ 0.5f, [RequestShot]() { RequestShot(TEXT("LFXProto_Gallery_B.png")); } });
	}
	if (bQuitWhenDone)
	{
		SequenceSteps.Add({ 1.0f, []() { FPlatformMisc::RequestExit(false, TEXT("LFXProto.Gallery")); } });
	}
	StartSequence();
}

void ULoadingFXProtoSubsystem::RunIconTravelTest(const FString& MapName, float ExtraLoadSeconds, bool bCold, bool bTestBackground, bool bSaveLoadingScreenFrame, bool bQuitWhenDone)
{
	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	if (!IconSubsystem)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("[IconTravel] ULoadingFXIconSubsystem not found"));
		return;
	}

	// Read when MoviePlayer is set up, so setting it now covers this run. Round sRGB values make the readback easy to read.
	const FLinearColor SavedBackgroundColor = GetDefault<ULoadingFXSettings>()->LoadingScreenBackgroundColor;
	if (bTestBackground)
	{
		GetMutableDefault<ULoadingFXSettings>()->LoadingScreenBackgroundColor = FLinearColor::FromSRGBColor(FColor(40, 70, 140));
	}
	UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] LoadingScreenBackgroundColor %s (sRGB %s)%s"),
		*GetDefault<ULoadingFXSettings>()->LoadingScreenBackgroundColor.ToString(),
		*GetDefault<ULoadingFXSettings>()->LoadingScreenBackgroundColor.ToFColor(true).ToString(), bTestBackground ? TEXT(", set for this run") : TEXT(""));

	auto RequestShot = [](const TCHAR* Name)
	{
		const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots") / Name);
		FScreenshotRequest::RequestScreenshot(Filename, /*bInShowUI*/ true, /*bAddUniqueSuffix*/ false);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] screenshot requested: %s"), *Filename);
	};

	auto StartTravel = [this, MapName, ExtraLoadSeconds]()
	{
		bIconTravelPending = true;
		TravelExtraLoadSeconds = ExtraLoadSeconds;
		TravelStartSeconds = FPlatformTime::Seconds();
		OpenLevel(MapName);
	};

	// Exercises the real subsystem instead of the prototype overlay: the prototype's own loading screen stays out
	// of the way (bTravelPending is false and the overlay is hidden).
	SequenceSteps.Reset();
	if (bCold)
	{
		// The README's own pattern (acquire, then Open Level) in a process that never showed the icon: its first draw
		// is on the loading screen, after the show delay (issue #5).
		SequenceSteps.Add({ 0.5f, [this, IconSubsystem, MapName, ExtraLoadSeconds, StartTravel, bSaveLoadingScreenFrame]()
		{
			// Three quarters of a second into the icon's time on the loading screen.
			StartIconFrameProbe(bSaveLoadingScreenFrame ? FPlatformTime::Seconds() + GetDefault<ULoadingFXSettings>()->IconShowDelay + 0.75 : 0.0);
			IconTravelAcquireSeconds = FPlatformTime::Seconds();
			IconTravelMovieStartSeconds = TNumericLimits<double>::Max();
			IconTravelLoadEndSeconds = TNumericLimits<double>::Max();
			IconTravelHandle = IconSubsystem->Acquire(TEXT("LFXProto.IconTravel (cold)"));
			UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] 1-3/5 cold: acquire and OpenLevel %s with +%.1fs simulated load in the same frame. The icon was never on screen: expect it on the loading screen %.2fs into the load"),
				*MapName, ExtraLoadSeconds, GetDefault<ULoadingFXSettings>()->IconShowDelay);
			StartTravel();
		} });
	}
	else
	{
		SequenceSteps.Add({ 0.5f, [this, IconSubsystem]()
		{
			UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] 1/5 acquire twice: a plain request and one owned by a throwaway actor"));
			IconTravelHandle = IconSubsystem->Acquire(TEXT("LFXProto.IconTravel"));
			AActor* Owner = GetWorld()->SpawnActor<AActor>();
			IconTravelOwner = Owner;
			const FLoadingFXIconHandle OwnedHandle = IconSubsystem->Acquire(TEXT("LFXProto.IconTravel (owned)"), Owner);
			UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] visible=%d requests=%d (expect %d, 2: the icon appears after IconShowDelay); handles active: %d %d (expect 1, 1)"),
				IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount(), GetDefault<ULoadingFXSettings>()->IconShowDelay > 0.0f ? 0 : 1,
				IconSubsystem->IsHandleActive(IconTravelHandle) ? 1 : 0, IconSubsystem->IsHandleActive(OwnedHandle) ? 1 : 0);
		} });
		SequenceSteps.Add({ 3.0f, [this, RequestShot]()
		{
			UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] 2/5 screenshot of the viewport icon, then Destroy() the owner actor (expect auto-release next tick)"));
			RequestShot(TEXT("LFXProto_Icon_Viewport.png"));
			if (AActor* Owner = Cast<AActor>(IconTravelOwner.Get()))
			{
				Owner->Destroy();
			}
		} });
		SequenceSteps.Add({ 1.0f, [IconSubsystem, MapName, ExtraLoadSeconds, StartTravel]()
		{
			UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] 3/5 requests=%d (expect 1); OpenLevel %s with +%.1fs simulated load, expecting the icon as loading screen"),
				IconSubsystem->GetRequestCount(), *MapName, ExtraLoadSeconds);
			IconSubsystem->DumpRequests();
			StartTravel();
		} });
	}
	SequenceSteps.Add({ ExtraLoadSeconds + 3.0f, [this, IconSubsystem, RequestShot, bCold, bSaveLoadingScreenFrame]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] 4/5 after travel: visible=%d requests=%d (expect 1, 1: viewport content survives LoadMap)"),
			IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount());
		if (bCold)
		{
			StopIconFrameProbe();
			ReportIconFrameProbe();
			if (bSaveLoadingScreenFrame && IconFrameProbe.IsValid())
			{
				const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots") / TEXT("LFXProto_LoadingScreen.png"));
				UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] loading screen frame saved=%d: %s"), IconFrameProbe->WriteSavedFrame(Filename) ? 1 : 0, *Filename);
			}
		}
		RequestShot(TEXT("LFXProto_Icon_AfterTravel.png"));
	} });
	SequenceSteps.Add({ 1.0f, [this, IconSubsystem]()
	{
		const bool bReleased = IconSubsystem->Release(IconTravelHandle);
		const bool bReleasedAgain = IconSubsystem->Release(IconTravelHandle);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] 5/5 release=%d, release again=%d, visible=%d (expect 1, 0, 0)"),
			bReleased ? 1 : 0, bReleasedAgain ? 1 : 0, IconSubsystem->IsIconVisible() ? 1 : 0);
	} });
	SequenceSteps.Add({ 1.0f, [bQuitWhenDone, bTestBackground, SavedBackgroundColor]()
	{
		if (bTestBackground)
		{
			GetMutableDefault<ULoadingFXSettings>()->LoadingScreenBackgroundColor = SavedBackgroundColor;
		}
		UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] finished"));
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("LFXProto.IconTravel"));
		}
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::RunUmgSpinnerTest(bool bTakeScreenshot, bool bQuitWhenDone)
{
	if (UmgRoot.IsValid() && !bTakeScreenshot && !bQuitWhenDone)
	{
		HideUmgSpinners();
		return;
	}

	UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
	if (!ViewportClient)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("No game viewport: cannot show the UMG spinners"));
		return;
	}

	if (!UmgRoot.IsValid())
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);

		// Each case is a ULoadingFXSpinner created at runtime (no widget blueprint needed) and hosted as Slate.
		auto AddSpinner = [this, &Row](const TCHAR* Caption, TFunctionRef<void(ULoadingFXSpinner*)> Setup)
		{
			ULoadingFXSpinner* Spinner = NewObject<ULoadingFXSpinner>(this);
			Setup(Spinner);
			UmgSpinners.Add(Spinner);

			Row->AddSlot()
			.AutoWidth()
			.Padding(8.0f)
			.VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					Spinner->TakeWidget()
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.0f, 4.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Caption))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
				]
			];

			UE_LOG(LogLoadingFXProto, Display, TEXT("[UmgSpinner] %s: material=%s size=%s desired=%s"), Caption,
				Spinner->GetMaterial() ? *Spinner->GetMaterial()->GetName() : TEXT("<project default>"),
				*Spinner->GetSize().ToString(), *Spinner->GetCachedWidget()->GetDesiredSize().ToString());
		};

		AddSpinner(TEXT("default (project material)"), [](ULoadingFXSpinner*) {});
		AddSpinner(TEXT("M_LoadingBoxes, 96px, orange"), [](ULoadingFXSpinner* Spinner)
		{
			Spinner->SetMaterial(LoadObject<UMaterialInterface>(nullptr, TEXT("/LoadingFX/Materials/M_LoadingBoxes.M_LoadingBoxes")));
			Spinner->SetSize(FVector2D(96.0, 96.0));
			Spinner->SetColorAndOpacity(FLinearColor(1.0f, 0.5f, 0.1f));
		});
		AddSpinner(TEXT("dynamic: PrimaryColor green, Speed 2"), [](ULoadingFXSpinner* Spinner)
		{
			UMaterialInstanceDynamic* Dynamic = Spinner->GetDynamicMaterial();
			if (Dynamic)
			{
				Dynamic->SetVectorParameterValue(TEXT("PrimaryColor"), FLinearColor(0.2f, 1.0f, 0.3f));
				Dynamic->SetScalarParameterValue(TEXT("Speed"), 2.0f);
			}
			UE_LOG(LogLoadingFXProto, Display, TEXT("[UmgSpinner] dynamic material: %s, parent=%s, second call returns the same: %d (expect 1)"),
				Dynamic ? *Dynamic->GetName() : TEXT("<null>"), Dynamic && Dynamic->Parent ? *Dynamic->Parent->GetName() : TEXT("<null>"),
				Spinner->GetDynamicMaterial() == Dynamic ? 1 : 0);
		});
		AddSpinner(TEXT("opacity 0.3"), [](ULoadingFXSpinner* Spinner) { Spinner->SetOpacity(0.3f); });
		AddSpinner(TEXT("wide 160x64"), [](ULoadingFXSpinner* Spinner) { Spinner->SetSize(FVector2D(160.0, 64.0)); });

		UmgRoot = SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Visibility(EVisibility::HitTestInvisible)
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.6f))
				.Padding(12.0f)
				[
					Row
				]
			];
		ViewportClient->AddViewportWidgetContent(UmgRoot.ToSharedRef(), LoadingFXProto::ViewportOverlayZOrder + 2);
	}

	if (!bTakeScreenshot && !bQuitWhenDone)
	{
		return;
	}

	SequenceSteps.Reset();
	if (bTakeScreenshot)
	{
		SequenceSteps.Add({ 4.0f, []()
		{
			const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots") / TEXT("LFXProto_UmgSpinner.png"));
			FScreenshotRequest::RequestScreenshot(Filename, /*bInShowUI*/ true, /*bAddUniqueSuffix*/ false);
			UE_LOG(LogLoadingFXProto, Display, TEXT("[UmgSpinner] screenshot requested: %s"), *Filename);
		} });
	}
	if (bQuitWhenDone)
	{
		SequenceSteps.Add({ 1.5f, []() { FPlatformMisc::RequestExit(false, TEXT("LFXProto.UmgSpinner")); } });
	}
	StartSequence();
}

void ULoadingFXProtoSubsystem::RunProgressBarTest(bool bTakeScreenshot, bool bQuitWhenDone)
{
	if (ProgressBarRoot.IsValid() && !bTakeScreenshot && !bQuitWhenDone)
	{
		HideProgressBars();
		return;
	}

	UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
	if (!ViewportClient)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("No game viewport: cannot show the progress bars"));
		return;
	}
	HideProgressBars();

	static const TCHAR* const Tag = TEXT("[ProgressBar]");
	const FVector2D BarSize(320.0, 16.0);
	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);

	// Each case is a UMG widget created at runtime (no widget blueprint needed), hosted as Slate under a caption.
	auto AddRow = [this, &Rows](const TCHAR* Caption, TFunctionRef<void(SHorizontalBox&)> Fill)
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		Fill(Row.Get());
		Rows->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 6.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Text(FText::FromString(Caption)).Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f, 0.0f, 0.0f)
			[
				Row
			]
		];
	};
	auto AddBar = [this, BarSize](SHorizontalBox& Row, TFunctionRef<void(ULoadingFXProgressBar*)> Setup) -> ULoadingFXProgressBar*
	{
		ULoadingFXProgressBar* Bar = NewObject<ULoadingFXProgressBar>(this);
		Bar->SetSize(BarSize);
		Setup(Bar);
		ProgressBarWidgets.Add(Bar);
		Row.AddSlot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)[Bar->TakeWidget()];
		return Bar;
	};
	auto AddSpinner = [this, BarSize](SHorizontalBox& Row, const TCHAR* MaterialPath)
	{
		ULoadingFXSpinner* Spinner = NewObject<ULoadingFXSpinner>(this);
		Spinner->SetMaterial(LoadObject<UMaterialInterface>(nullptr, MaterialPath));
		Spinner->SetSize(BarSize);
		ProgressBarWidgets.Add(Spinner);
		Row.AddSlot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)[Spinner->TakeWidget()];
	};

	// 1. Driven by a real load of the prototype's material list: On Progress -> Set Progress, as a Blueprint would do.
	TWeakObjectPtr<ULoadingFXProgressBar> LoaderBar;
	AddRow(TEXT("1. loader-driven: Load Assets Async of the material list -> Set Progress (default material, SmoothingTime 0.25)"), [&](SHorizontalBox& Row)
	{
		LoaderBar = AddBar(Row, [](ULoadingFXProgressBar*) {});
	});
	// 2. Scripted increases: the displayed value lags the target for SmoothingTime, then matches it.
	TWeakObjectPtr<ULoadingFXProgressBar> ScriptedBar;
	AddRow(TEXT("2. scripted: 0 -> 0.25 -> 0.6 -> 1 one second apart, SmoothingTime 0.5 (the fill slides)"), [&](SHorizontalBox& Row)
	{
		ScriptedBar = AddBar(Row, [](ULoadingFXProgressBar* Bar) { Bar->SetSmoothingTime(0.5f); });
	});
	// 3. A decrease is applied at once.
	TWeakObjectPtr<ULoadingFXProgressBar> DecreaseBar;
	AddRow(TEXT("3. decrease: 0.8, then 0.2 after 0.7 s (shown at once, SmoothingTime 0.5)"), [&](SHorizontalBox& Row)
	{
		DecreaseBar = AddBar(Row, [](ULoadingFXProgressBar* Bar) { Bar->SetSmoothingTime(0.5f); });
	});
	// 4. Fixed values: the hairline fade near 0 (0.003 of 320 px is about one pixel), and the ends.
	AddRow(TEXT("4. fixed, SmoothingTime 0: Progress 0 / 0.003 / 0.02 / 0.5 / 1"), [&](SHorizontalBox& Row)
	{
		for (const float Value : { 0.0f, 0.003f, 0.02f, 0.5f, 1.0f })
		{
			AddBar(Row, [Value](ULoadingFXProgressBar* Bar) { Bar->SetSmoothingTime(0.0f); Bar->SetProgress(Value); });
		}
	});
	// 5. The dynamic instance is separate from Material, and PrimaryColor can be changed on it (the sheen is visible on a colored bar).
	AddRow(TEXT("5. Get Dynamic Material: PrimaryColor blue, Progress 0.65 (sheen visible); Material stays empty"), [&](SHorizontalBox& Row)
	{
		AddBar(Row, [](ULoadingFXProgressBar* Bar)
		{
			Bar->SetProgress(0.65f);
			UMaterialInstanceDynamic* Dynamic = Bar->GetDynamicMaterial();
			if (Dynamic)
			{
				Dynamic->SetVectorParameterValue(TEXT("PrimaryColor"), FLinearColor(0.18f, 0.5f, 0.88f));
			}
			UE_LOG(LogLoadingFXProto, Display, TEXT("%s 5: GetMaterial=%s (expect <null>: the instance never replaces Material), dynamic=%s parent=%s, second call returns the same: %d (expect 1)"),
				Tag, Bar->GetMaterial() ? *Bar->GetMaterial()->GetName() : TEXT("<null>"),
				Dynamic ? *Dynamic->GetName() : TEXT("<null>"), Dynamic && Dynamic->Parent ? *Dynamic->Parent->GetName() : TEXT("<null>"),
				Bar->GetDynamicMaterial() == Dynamic ? 1 : 0);
		});
	});
	// 6. A material without the Progress parameter in the progress bar widget: the write is harmless, the bar animates on its own.
	AddRow(TEXT("6. Material = M_LoadingBarStripes in the progress bar widget (Progress has no effect) / 7. square 48x48, Progress 0.5"), [&](SHorizontalBox& Row)
	{
		AddBar(Row, [](ULoadingFXProgressBar* Bar)
		{
			Bar->SetMaterial(LoadObject<UMaterialInterface>(nullptr, TEXT("/LoadingFX/Materials/M_LoadingBarStripes.M_LoadingBarStripes")));
			Bar->SetProgress(0.5f);
		});
		AddBar(Row, [](ULoadingFXProgressBar* Bar) { Bar->SetSize(FVector2D(48.0, 48.0)); Bar->SetProgress(0.5f); });
	});
	// 8. The indeterminate bars through the plain spinner widget.
	AddRow(TEXT("8. ULoadingFXSpinner: M_LoadingBarSlide / M_LoadingBarStripes at 320x16"), [&](SHorizontalBox& Row)
	{
		AddSpinner(Row, TEXT("/LoadingFX/Materials/M_LoadingBarSlide.M_LoadingBarSlide"));
		AddSpinner(Row, TEXT("/LoadingFX/Materials/M_LoadingBarStripes.M_LoadingBarStripes"));
	});
	// 9. The ring in the progress bar widget: driven by the same load as bar 1, then fixed values (the hairline fade at
	// 0.003, the closing gap at 0.999, the percentage 0 / 0 / 50 / 99 / 100).
	TWeakObjectPtr<ULoadingFXProgressBar> RingLoaderBar;
	AddRow(TEXT("9. Material = M_LoadingRingFill at 96x96: loader-driven like 1, then Progress 0 / 0.003 / 0.5 / 0.999 / 1"), [&](SHorizontalBox& Row)
	{
		UMaterialInterface* Ring = LoadObject<UMaterialInterface>(nullptr, TEXT("/LoadingFX/Materials/M_LoadingRingFill.M_LoadingRingFill"));
		RingLoaderBar = AddBar(Row, [Ring](ULoadingFXProgressBar* Bar) { Bar->SetMaterial(Ring); Bar->SetSize(FVector2D(96.0, 96.0)); });
		for (const float Value : { 0.0f, 0.003f, 0.5f, 0.999f, 1.0f })
		{
			AddBar(Row, [Ring, Value](ULoadingFXProgressBar* Bar)
			{
				Bar->SetMaterial(Ring);
				Bar->SetSize(FVector2D(96.0, 96.0));
				Bar->SetSmoothingTime(0.0f);
				Bar->SetProgress(Value);
			});
		}
	});

	ProgressBarRoot = SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Visibility(EVisibility::HitTestInvisible)
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.75f))
			.Padding(12.0f)
			[
				Rows
			]
		];
	ViewportClient->AddViewportWidgetContent(ProgressBarRoot.ToSharedRef(), LoadingFXProto::ViewportOverlayZOrder + 2);

	// The loader-driven bar: every entry of the material list. Entries already in memory finish at once (one step each),
	// the rest as they load; in a fresh process most of them load now.
	if (ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>())
	{
		TArray<FSoftObjectPath> Paths;
		for (const LoadingFXProto::FMaterialEntry& Entry : LoadingFXProto::MaterialEntries)
		{
			Paths.Add(FSoftObjectPath(Entry.Path));
		}
		const double StartSeconds = FPlatformTime::Seconds();
		ProgressBarLoadHandle = Loader->LoadAssetsAsync(Paths, TEXT("LFXProto.ProgressBar"), this, false,
			FLoadingFXLoadCompleted::CreateWeakLambda(this, [LoaderBar, StartSeconds](FLoadingFXLoadHandle, const TArray<UObject*>& LoadedAssets)
			{
				UE_LOG(LogLoadingFXProto, Display, TEXT("%s 1: load completed after %.2f s, %d asset(s); displayed progress %.2f (reaches 1 within SmoothingTime)"),
					Tag, FPlatformTime::Seconds() - StartSeconds, LoadedAssets.Num(), LoaderBar.IsValid() ? LoaderBar->GetDisplayedProgress() : -1.0f);
			}),
			FLoadingFXLoadProgressChanged::CreateWeakLambda(this, [LoaderBar, RingLoaderBar, StartSeconds](FLoadingFXLoadHandle, float Progress)
			{
				if (LoaderBar.IsValid())
				{
					LoaderBar->SetProgress(Progress);
				}
				if (RingLoaderBar.IsValid())
				{
					RingLoaderBar->SetProgress(Progress);
				}
				UE_LOG(LogLoadingFXProto, Display, TEXT("%s 1: progress %.2f at %.2f s -> Set Progress"), Tag, Progress, FPlatformTime::Seconds() - StartSeconds);
			}));
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s 1: Load Assets Async of %d paths started"), Tag, Paths.Num());
	}

	SequenceSteps.Reset();
	auto LogDisplayed = [ScriptedBar](const TCHAR* When, const TCHAR* Expect)
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s 2: %s displayed=%.3f target=%.2f (expect %s)"), Tag, When,
			ScriptedBar.IsValid() ? ScriptedBar->GetDisplayedProgress() : -1.0f, ScriptedBar.IsValid() ? ScriptedBar->GetProgress() : -1.0f, Expect);
	};
	SequenceSteps.Add({ 0.5f, [DecreaseBar]() { if (DecreaseBar.IsValid()) { DecreaseBar->SetProgress(0.8f); } } });
	SequenceSteps.Add({ 0.5f, [ScriptedBar, LogDisplayed]() { if (ScriptedBar.IsValid()) { ScriptedBar->SetProgress(0.25f); } LogDisplayed(TEXT("right after Set Progress 0.25"), TEXT("displayed still 0")); } });
	SequenceSteps.Add({ 0.2f, [DecreaseBar]()
	{
		if (DecreaseBar.IsValid())
		{
			DecreaseBar->SetProgress(0.2f);
			UE_LOG(LogLoadingFXProto, Display, TEXT("%s 3: Set Progress 0.2 after 0.8: displayed=%.3f right away (expect 0.200: a decrease is not animated)"), Tag, DecreaseBar->GetDisplayedProgress());
		}
	} });
	SequenceSteps.Add({ 0.05f, [LogDisplayed]() { LogDisplayed(TEXT("0.25 s later"), TEXT("between 0 and 0.25")); } });
	SequenceSteps.Add({ 0.45f, [LogDisplayed]() { LogDisplayed(TEXT("0.7 s later"), TEXT("0.250")); } });
	SequenceSteps.Add({ 0.3f, [ScriptedBar]() { if (ScriptedBar.IsValid()) { ScriptedBar->SetProgress(0.6f); } } });
	SequenceSteps.Add({ 0.25f, [LogDisplayed]() { LogDisplayed(TEXT("0.25 s after Set Progress 0.6"), TEXT("about 0.425")); } });
	SequenceSteps.Add({ 0.75f, [ScriptedBar, LogDisplayed]() { LogDisplayed(TEXT("1 s after Set Progress 0.6"), TEXT("0.600")); if (ScriptedBar.IsValid()) { ScriptedBar->SetProgress(1.0f); } } });
	SequenceSteps.Add({ 0.7f, [LogDisplayed]() { LogDisplayed(TEXT("0.7 s after Set Progress 1"), TEXT("1.000")); } });
	if (bTakeScreenshot)
	{
		// Leaves time for the bar materials' shaders to compile on a first run; case 2 is complete by then.
		SequenceSteps.Add({ 1.0f, []() { LoadingFXProto::RequestScreenshot(TEXT("ProgressBar"), TEXT("LFXProto_ProgressBar.png")); } });
	}
	if (bQuitWhenDone)
	{
		SequenceSteps.Add({ 1.5f, []() { FPlatformMisc::RequestExit(false, TEXT("LFXProto.ProgressBar")); } });
	}
	StartSequence();
}

void ULoadingFXProtoSubsystem::HideProgressBars()
{
	if (ProgressBarRoot.IsValid())
	{
		if (UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient())
		{
			ViewportClient->RemoveViewportWidgetContent(ProgressBarRoot.ToSharedRef());
		}
	}
	ProgressBarRoot.Reset();
	if (ProgressBarLoadHandle.IsValid())
	{
		if (ULoadingFXLoaderSubsystem* Loader = GetGameInstance() ? GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>() : nullptr)
		{
			Loader->Release(ProgressBarLoadHandle);
		}
		ProgressBarLoadHandle.Invalidate();
	}
	ProgressBarWidgets.Reset();
}

void ULoadingFXProtoSubsystem::HideUmgSpinners()
{
	if (UmgRoot.IsValid())
	{
		if (UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient())
		{
			ViewportClient->RemoveViewportWidgetContent(UmgRoot.ToSharedRef());
		}
	}
	UmgRoot.Reset();

	for (UWidget* Spinner : UmgSpinners)
	{
		if (Spinner)
		{
			Spinner->ReleaseSlateResources(true);
		}
	}
	UmgSpinners.Reset();
}

void ULoadingFXProtoSubsystem::StartSequence()
{
	NextSequenceStep = 0;
	NextSequenceStepTime = FPlatformTime::Seconds() + SequenceSteps[0].DelayBefore;
	if (!SequenceTickerHandle.IsValid())
	{
		SequenceTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::TickSequence));
	}
}

TSharedRef<SLoadingFXProtoOverlay> ULoadingFXProtoSubsystem::MakeOverlay(const FString& Label)
{
	LoadMaterials();

	TArray<SLoadingFXProtoOverlay::FTile> Tiles;
	for (int32 Index = 0; Index < Materials.Num(); ++Index)
	{
		Tiles.Add({ Materials[Index], MaterialCaptions[Index] });
	}
	return SNew(SLoadingFXProtoOverlay).Label(Label).Tiles(Tiles);
}

void ULoadingFXProtoSubsystem::ShowViewportOverlay()
{
	if (ViewportOverlay.IsValid())
	{
		return;
	}

	UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
	if (!ViewportClient)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("No game viewport: cannot show the overlay"));
		return;
	}

	ViewportOverlay = MakeOverlay(TEXT("Viewport"));
	ViewportOverlayRoot = SNew(SBox)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(24.0f)
		.Visibility(EVisibility::HitTestInvisible)
		[
			ViewportOverlay.ToSharedRef()
		];

	// Viewport content (not AddToViewport) survives map travel.
	ViewportClient->AddViewportWidgetContent(ViewportOverlayRoot.ToSharedRef(), LoadingFXProto::ViewportOverlayZOrder);
}

void ULoadingFXProtoSubsystem::HideViewportOverlay()
{
	if (ViewportOverlayRoot.IsValid())
	{
		if (UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient())
		{
			ViewportClient->RemoveViewportWidgetContent(ViewportOverlayRoot.ToSharedRef());
		}
	}
	ViewportOverlayRoot.Reset();
	ViewportOverlay.Reset();
}

void ULoadingFXProtoSubsystem::ShowGallery()
{
	if (GalleryRoot.IsValid())
	{
		return;
	}

	UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
	if (!ViewportClient)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("No game viewport: cannot show the gallery"));
		return;
	}

	LoadMaterials();
	TArray<SLoadingFXProtoGallery::FRow> Rows;
	for (int32 Index = 0; Index < Materials.Num(); ++Index)
	{
		Rows.Add({ Materials[Index], MaterialCaptions[Index] });
	}

	// Each row is about 144 px tall, so from eight materials on the gallery outgrows a 1080 px viewport. Scale it down
	// to fit rather than cut rows off. The materials stay sharp: PixelSize comes from the screen derivatives.
	GalleryRoot = SNew(SBox)
		.Padding(24.0f)
		.Visibility(EVisibility::HitTestInvisible)
		[
			SNew(SScaleBox)
			.Stretch(EStretch::ScaleToFit)
			.StretchDirection(EStretchDirection::DownOnly)
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Top)
			[
				SNew(SLoadingFXProtoGallery).Rows(Rows)
			]
		];
	ViewportClient->AddViewportWidgetContent(GalleryRoot.ToSharedRef(), LoadingFXProto::ViewportOverlayZOrder + 1);
}

void ULoadingFXProtoSubsystem::HideGallery()
{
	if (GalleryRoot.IsValid())
	{
		if (UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient())
		{
			ViewportClient->RemoveViewportWidgetContent(GalleryRoot.ToSharedRef());
		}
	}
	GalleryRoot.Reset();
}

void ULoadingFXProtoSubsystem::RunShowcase(float TileSize, bool bShowReference, ELoadingFXProtoShowcaseSet Set, const TArray<FString>& OnlyNames, bool bPlain, bool bAnimateProgress, bool bTakeScreenshot, bool bQuitWhenDone)
{
	if (ShowcaseRoot.IsValid() && !bTakeScreenshot && !bQuitWhenDone)
	{
		HideShowcase();
		return;
	}

	HideShowcase();
	ShowShowcase(TileSize, bShowReference, Set, OnlyNames, bPlain, bAnimateProgress);
	if (!bTakeScreenshot && !bQuitWhenDone)
	{
		return;
	}

	SequenceSteps.Reset();
	if (bTakeScreenshot)
	{
		// The delay leaves time for the materials' shaders to finish compiling.
		SequenceSteps.Add({ 4.0f, []()
		{
			const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots") / TEXT("LFXProto_Showcase.png"));
			FScreenshotRequest::RequestScreenshot(Filename, /*bInShowUI*/ true, /*bAddUniqueSuffix*/ false);
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Showcase] screenshot requested: %s"), *Filename);
		} });
	}
	if (bQuitWhenDone)
	{
		SequenceSteps.Add({ 1.0f, []() { FPlatformMisc::RequestExit(false, TEXT("LFXProto.Showcase")); } });
	}
	StartSequence();
}

void ULoadingFXProtoSubsystem::ShowShowcase(float TileSize, bool bShowReference, ELoadingFXProtoShowcaseSet Set, const TArray<FString>& OnlyNames, bool bPlain, bool bAnimateProgress)
{
	if (ShowcaseRoot.IsValid())
	{
		return;
	}

	UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
	if (!ViewportClient)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("No game viewport: cannot show the showcase"));
		return;
	}

	// Only the plugin's bundled materials: the prototype's own test variants under /Game look the same as their originals.
	LoadMaterials();
	TArray<SLoadingFXProtoShowcase::FTile> Tiles;
	for (UMaterialInterface* Material : Materials)
	{
		if (!Material || !Material->GetPathName().StartsWith(TEXT("/LoadingFX/")))
		{
			continue;
		}
		const bool bIsBar = LoadingFXProto::IsBarMaterial(Material);
		if ((Set == ELoadingFXProtoShowcaseSet::Spinners && bIsBar) || (Set == ELoadingFXProtoShowcaseSet::Bars && !bIsBar))
		{
			continue;
		}
		if (OnlyNames.Num() > 0 && !OnlyNames.ContainsByPredicate([Material](const FString& Name)
			{
				return Material->GetName().Equals(TEXT("M_Loading") + Name, ESearchCase::IgnoreCase);
			}))
		{
			continue;
		}
		UMaterialInterface* TileMaterial = Material;
		float DefaultProgress = 0.0f;
		if (bAnimateProgress && Material->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Progress")), DefaultProgress))
		{
			UMaterialInstanceDynamic* ProgressMaterial = UMaterialInstanceDynamic::Create(Material, this);
			ShowcaseProgressMaterials.Add(ProgressMaterial);
			TileMaterial = ProgressMaterial;
		}
		Tiles.Add({ TileMaterial, Material->GetName(), bIsBar ? LoadingFXProto::BarAspectRatio : 1.0f });
	}
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Showcase] %d materials at %.0f px, reference shapes=%d, plain=%d"),
		Tiles.Num(), TileSize, bShowReference ? 1 : 0, bPlain ? 1 : 0);

	ShowcaseRoot = SNew(SLoadingFXProtoShowcase)
		.Tiles(Tiles)
		.TileSize(TileSize)
		.ShowReference(bShowReference)
		.Plain(bPlain)
		.ProgressMaterials(ObjectPtrDecay(ShowcaseProgressMaterials))
		.Visibility(EVisibility::HitTestInvisible);
	ViewportClient->AddViewportWidgetContent(ShowcaseRoot.ToSharedRef(), LoadingFXProto::ViewportOverlayZOrder + 2);
}

void ULoadingFXProtoSubsystem::HideShowcase()
{
	if (ShowcaseRoot.IsValid())
	{
		if (UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient())
		{
			ViewportClient->RemoveViewportWidgetContent(ShowcaseRoot.ToSharedRef());
		}
	}
	ShowcaseRoot.Reset();
	ShowcaseProgressMaterials.Reset();
}

void ULoadingFXProtoSubsystem::RunPreloadTest(bool bTakeScreenshot, bool bQuitWhenDone)
{
	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	if (!IconSubsystem)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("[Preload] ULoadingFXIconSubsystem not found"));
		return;
	}

	SequenceSteps.Reset();
	SequenceSteps.Add({ 0.0f, [this, IconSubsystem]()
	{
		const TSoftObjectPtr<UMaterialInterface>& IconMaterialPtr = GetDefault<ULoadingFXSettings>()->LoadingIconMaterial;
		UMaterialInterface* IconMaterial = IconMaterialPtr.Get();
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] 1/4 before Acquire: icon material %s in memory=%d (expect 1), sync loads of its package so far=%d (expect 0), early request active=%d"),
			*IconMaterialPtr.ToString(), IconMaterial ? 1 : 0, IconPackageSyncLoads, IconSubsystem->IsHandleActive(EarlyAcquireHandle) ? 1 : 0);
		LoadingFXProto::LogPSOPrecacheState(TEXT("1/4 icon material, before Acquire:"), IconMaterial);

		const int32 SyncLoadsBefore = IconPackageSyncLoads;
		const double AcquireStartSeconds = FPlatformTime::Seconds();
		PreloadTestHandle = LoadingFXProto::AcquireWithoutShowDelay(*IconSubsystem, TEXT("LFXProto.Preload"));
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] 2/4 Acquire took %.2f ms, sync loads of the icon material package during it=%d (expect 0), visible=%d (expect 1)"),
			(FPlatformTime::Seconds() - AcquireStartSeconds) * 1000.0, IconPackageSyncLoads - SyncLoadsBefore, IconSubsystem->IsIconVisible() ? 1 : 0);

		// The control: a material loaded only now, as the icon material was before the preload. Its PSO compiles
		// start at this load, so right after it they are expected to be still in flight (or not collected yet).
		const double ControlLoadStartSeconds = FPlatformTime::Seconds();
		PreloadControlMaterial = LoadObject<UMaterialInterface>(nullptr, LoadingFXProto::PreloadControlMaterialPath);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] 2/4 control %s loaded on demand in %.2f ms"),
			LoadingFXProto::PreloadControlMaterialPath, (FPlatformTime::Seconds() - ControlLoadStartSeconds) * 1000.0);
		LoadingFXProto::LogPSOPrecacheState(TEXT("2/4 control, right after its load:"), PreloadControlMaterial);
	} });
	SequenceSteps.Add({ 3.0f, [this, bTakeScreenshot]()
	{
		LoadingFXProto::LogPSOPrecacheState(TEXT("3/4 icon material, 3 s later:"), GetDefault<ULoadingFXSettings>()->LoadingIconMaterial.Get());
		LoadingFXProto::LogPSOPrecacheState(TEXT("3/4 control, 3 s later:"), PreloadControlMaterial);
		if (bTakeScreenshot)
		{
			LoadingFXProto::RequestScreenshot(TEXT("Preload"), TEXT("LFXProto_Preload.png"));
		}
	} });
	SequenceSteps.Add({ 1.0f, [this, IconSubsystem]()
	{
		const bool bReleased = IconSubsystem->Release(PreloadTestHandle);
		const bool bReleasedEarly = IconSubsystem->Release(EarlyAcquireHandle);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] 4/4 release=%d, early release=%d (1 with -LFXProtoEarlyAcquire), visible=%d (expect 0), icon package sync loads in total=%d (expect 0)"),
			bReleased ? 1 : 0, bReleasedEarly ? 1 : 0, IconSubsystem->IsIconVisible() ? 1 : 0, IconPackageSyncLoads);
	} });
	SequenceSteps.Add({ 0.5f, [bQuitWhenDone]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] finished"));
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("LFXProto.Preload"));
		}
	} });

	StartSequence();
}

ULoadingFXIconSubsystem* ULoadingFXProtoSubsystem::BeginIconTest(const TCHAR* Tag)
{
	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	if (!IconSubsystem)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s ULoadingFXIconSubsystem not found"), Tag);
		return nullptr;
	}
	if (IconSubsystem->IsIconVisible() || IconSubsystem->GetRequestCount() > 0)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s the loading icon is in use: release its requests first (LoadingFX.Icon.Hide all)"), Tag);
		return nullptr;
	}
	if (!IconVisibilityChangedHandle.IsValid())
	{
		IconVisibilityChangedHandle = IconSubsystem->OnVisibilityChangedNative.AddUObject(this, &ThisClass::HandleIconVisibilityChanged);
	}
	return IconSubsystem;
}

void ULoadingFXProtoSubsystem::EndIconTest(const TCHAR* Tag, bool bQuitWhenDone)
{
	if (ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>())
	{
		IconSubsystem->OnVisibilityChangedNative.Remove(IconVisibilityChangedHandle);
	}
	IconVisibilityChangedHandle.Reset();
	UE_LOG(LogLoadingFXProto, Display, TEXT("%s finished"), Tag);
	if (bQuitWhenDone)
	{
		FPlatformMisc::RequestExit(false, Tag);
	}
}

void ULoadingFXProtoSubsystem::StartIconCase(const TCHAR* Tag, const FString& Description)
{
	UE_LOG(LogLoadingFXProto, Display, TEXT("%s %s"), Tag, *Description);
	IconTestEvents.Reset();
	IconTestCaseStartSeconds = FPlatformTime::Seconds();
	IconTestHandle = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>()->Acquire(TEXT("LFXProto.IconTest"));
}

void ULoadingFXProtoSubsystem::ReportIconCase(const TCHAR* Tag, const TCHAR* Step, const FString& Expect) const
{
	const ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	FString Events;
	for (const TPair<bool, double>& Event : IconTestEvents)
	{
		Events += FString::Printf(TEXT(" %s@%.2fs"), Event.Key ? TEXT("show") : TEXT("hide"), Event.Value - IconTestCaseStartSeconds);
	}
	UE_LOG(LogLoadingFXProto, Display, TEXT("%s   %s at %.2fs: visible=%d requests=%d events:%s (expect %s)"),
		Tag, Step, FPlatformTime::Seconds() - IconTestCaseStartSeconds, IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount(),
		Events.IsEmpty() ? TEXT(" none") : *Events, *Expect);
}

void ULoadingFXProtoSubsystem::StartIconTestTravel(float Seconds)
{
	// The IconTravel path: HandleMoviePlaybackStarted simulates the load inside LoadMap, HandlePostLoadMap logs its duration.
	bIconTravelPending = true;
	TravelExtraLoadSeconds = Seconds;
	TravelStartSeconds = FPlatformTime::Seconds();
	OpenLevel(LoadingFXProto::TravelTestMap);
}

void ULoadingFXProtoSubsystem::RunMinDisplayTest(bool bQuitWhenDone)
{
	static const TCHAR* const Tag = TEXT("[MinDisplay]");
	ULoadingFXIconSubsystem* IconSubsystem = BeginIconTest(Tag);
	if (!IconSubsystem)
	{
		return;
	}

	// The cases run against the project's setting (case 5 sets it to 0 for a moment), with the show delay off so the
	// icon appears at each request. The expected values assume the minimum is long enough to still be holding the
	// icon 0.6 s after it appeared.
	ULoadingFXSettings* Settings = GetMutableDefault<ULoadingFXSettings>();
	const float MinTime = Settings->IconMinimumDisplayTime;
	const float SavedShowDelay = Settings->IconShowDelay;
	Settings->IconShowDelay = 0.0f;
	UE_LOG(LogLoadingFXProto, Display, TEXT("%s IconMinimumDisplayTime=%.2fs (IconShowDelay set to 0 for the test)"), Tag, MinTime);
	if (MinTime < 0.8f)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s the expected values assume IconMinimumDisplayTime >= 0.8 s"), Tag);
	}

	const FString ExpectHeld = FString::Printf(TEXT("visible=1 requests=0, show@0.00s only: held until %.2fs"), MinTime);
	const FString ExpectHidden = FString::Printf(TEXT("visible=0, show@0.00s hide@%.2fs"), MinTime);

	SequenceSteps.Reset();

	SequenceSteps.Add({ 0.5f, [this]() { StartIconCase(Tag, TEXT("1/5 short request: release after 0.2 s")); } });
	SequenceSteps.Add({ 0.2f, [this, IconSubsystem, ExpectHeld]()
	{
		IconSubsystem->Release(IconTestHandle);
		ReportIconCase(Tag, TEXT("released"), ExpectHeld);
	} });
	SequenceSteps.Add({ MinTime, [this, ExpectHidden]() { ReportIconCase(Tag, TEXT("after the minimum display time"), ExpectHidden); } });

	SequenceSteps.Add({ 0.5f, [this]() { StartIconCase(Tag, TEXT("2/5 acquire again while held: release at 0.2 s, acquire at 0.4 s, release at 0.6 s")); } });
	SequenceSteps.Add({ 0.2f, [this, IconSubsystem]() { IconSubsystem->Release(IconTestHandle); } });
	SequenceSteps.Add({ 0.2f, [this, IconSubsystem]()
	{
		IconTestHandle = IconSubsystem->Acquire(TEXT("LFXProto.IconTest (again)"));
		ReportIconCase(Tag, TEXT("acquired again"), TEXT("visible=1 requests=1, show@0.00s only: no hide in between"));
	} });
	SequenceSteps.Add({ 0.2f, [this, IconSubsystem, ExpectHeld]()
	{
		IconSubsystem->Release(IconTestHandle);
		IconSubsystem->DumpRequests();
		ReportIconCase(Tag, TEXT("released again"), ExpectHeld + TEXT(", counted from the first show"));
	} });
	SequenceSteps.Add({ MinTime, [this, ExpectHidden]() { ReportIconCase(Tag, TEXT("after the minimum display time"), ExpectHidden); } });

	SequenceSteps.Add({ 0.5f, [this, MinTime]() { StartIconCase(Tag, FString::Printf(TEXT("3/5 long request: release after %.2f s"), MinTime + 0.3f)); } });
	SequenceSteps.Add({ MinTime + 0.3f, [this, IconSubsystem, MinTime]()
	{
		IconSubsystem->Release(IconTestHandle);
		ReportIconCase(Tag, TEXT("released"), FString::Printf(TEXT("visible=0 requests=0, show@0.00s hide@%.2fs: hidden at the release"), MinTime + 0.3f));
	} });

	SequenceSteps.Add({ 0.5f, [this]() { StartIconCase(Tag, TEXT("4/5 ReleaseAll after 0.2 s")); } });
	SequenceSteps.Add({ 0.2f, [this, IconSubsystem, ExpectHeld]()
	{
		IconSubsystem->ReleaseAll();
		IconTestHandle.Invalidate();
		ReportIconCase(Tag, TEXT("released all"), ExpectHeld);
	} });
	SequenceSteps.Add({ MinTime, [this, ExpectHidden]() { ReportIconCase(Tag, TEXT("after the minimum display time"), ExpectHidden); } });

	SequenceSteps.Add({ 0.5f, [this]()
	{
		GetMutableDefault<ULoadingFXSettings>()->IconMinimumDisplayTime = 0.0f;
		StartIconCase(Tag, TEXT("5/5 IconMinimumDisplayTime=0: release after 0.2 s"));
	} });
	SequenceSteps.Add({ 0.2f, [this, IconSubsystem, MinTime]()
	{
		IconSubsystem->Release(IconTestHandle);
		GetMutableDefault<ULoadingFXSettings>()->IconMinimumDisplayTime = MinTime;
		ReportIconCase(Tag, TEXT("released"), TEXT("visible=0 requests=0, show@0.00s hide@0.20s: hidden at the release"));
	} });

	SequenceSteps.Add({ 0.5f, [this, SavedShowDelay, bQuitWhenDone]()
	{
		GetMutableDefault<ULoadingFXSettings>()->IconShowDelay = SavedShowDelay;
		EndIconTest(Tag, bQuitWhenDone);
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::RunShowDelayTest(bool bQuitWhenDone)
{
	static const TCHAR* const Tag = TEXT("[ShowDelay]");
	ULoadingFXIconSubsystem* IconSubsystem = BeginIconTest(Tag);
	if (!IconSubsystem)
	{
		return;
	}

	// The cases run against the project's settings (case 5 sets the delay to 0 for a moment). The expected values
	// assume a delay of at least 0.4 s, and a delay plus minimum display time that is over before case 6's load is.
	const ULoadingFXSettings* Settings = GetDefault<ULoadingFXSettings>();
	const float Delay = Settings->IconShowDelay;
	const float MinTime = Settings->IconMinimumDisplayTime;
	UE_LOG(LogLoadingFXProto, Display, TEXT("%s IconShowDelay=%.2fs IconMinimumDisplayTime=%.2fs"), Tag, Delay, MinTime);
	if (Delay < 0.4f || Delay + MinTime > 1.8f)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s the expected values assume IconShowDelay >= 0.4 s and IconShowDelay + IconMinimumDisplayTime <= 1.8 s"), Tag);
	}

	const FString ExpectHeld = FString::Printf(TEXT("visible=1 requests=0, show@%.2fs only: held until %.2fs"), Delay, Delay + MinTime);
	const FString ExpectHidden = FString::Printf(TEXT("visible=0, show@%.2fs hide@%.2fs"), Delay, Delay + MinTime);

	SequenceSteps.Reset();

	SequenceSteps.Add({ 0.5f, [this, Delay]() { StartIconCase(Tag, FString::Printf(TEXT("1/7 short request: release at %.2f s, within the delay"), Delay * 0.5f)); } });
	SequenceSteps.Add({ Delay * 0.5f, [this, IconSubsystem]()
	{
		IconSubsystem->Release(IconTestHandle);
		ReportIconCase(Tag, TEXT("released"), TEXT("visible=0 requests=0, no events: the icon never appeared"));
	} });
	SequenceSteps.Add({ Delay, [this]() { ReportIconCase(Tag, TEXT("after the delay would have ended"), TEXT("visible=0, no events")); } });

	SequenceSteps.Add({ 0.5f, [this, Delay, MinTime]() { StartIconCase(Tag, FString::Printf(TEXT("2/7 long request: release at %.2f s"), Delay + MinTime + 0.3f)); } });
	SequenceSteps.Add({ Delay - 0.1f, [this]() { ReportIconCase(Tag, TEXT("just before the delay ends"), TEXT("visible=0 requests=1, no events")); } });
	SequenceSteps.Add({ 0.2f, [this, Delay]() { ReportIconCase(Tag, TEXT("just after the delay"), FString::Printf(TEXT("visible=1 requests=1, show@%.2fs"), Delay)); } });
	SequenceSteps.Add({ MinTime + 0.2f, [this, IconSubsystem, Delay, MinTime]()
	{
		IconSubsystem->Release(IconTestHandle);
		ReportIconCase(Tag, TEXT("released"), FString::Printf(TEXT("visible=0 requests=0, show@%.2fs hide@%.2fs: hidden at the release"), Delay, Delay + MinTime + 0.3f));
	} });

	SequenceSteps.Add({ 0.5f, [this, Delay]() { StartIconCase(Tag, FString::Printf(TEXT("3/7 release soon after the icon appears: release at %.2f s"), Delay + 0.2f)); } });
	SequenceSteps.Add({ Delay + 0.2f, [this, IconSubsystem, ExpectHeld]()
	{
		IconSubsystem->Release(IconTestHandle);
		ReportIconCase(Tag, TEXT("released"), ExpectHeld);
	} });
	SequenceSteps.Add({ MinTime, [this, ExpectHidden]() { ReportIconCase(Tag, TEXT("after the minimum display time"), ExpectHidden); } });

	SequenceSteps.Add({ 0.5f, [this, Delay]()
	{
		StartIconCase(Tag, FString::Printf(TEXT("4/7 two requests: second at %.2f s, first released at %.2f s, second at %.2f s"), Delay * 0.5f, Delay * 0.75f, Delay + 0.2f));
	} });
	SequenceSteps.Add({ Delay * 0.5f, [this, IconSubsystem]() { IconTestSecondHandle = IconSubsystem->Acquire(TEXT("LFXProto.IconTest (second)")); } });
	SequenceSteps.Add({ Delay * 0.25f, [this, IconSubsystem]()
	{
		IconSubsystem->Release(IconTestHandle);
		ReportIconCase(Tag, TEXT("first released"), TEXT("visible=0 requests=1, no events"));
	} });
	SequenceSteps.Add({ Delay * 0.25f + 0.1f, [this, Delay]()
	{
		ReportIconCase(Tag, TEXT("after the delay"), FString::Printf(TEXT("visible=1 requests=1, show@%.2fs: the delay counts from the first request"), Delay));
	} });
	SequenceSteps.Add({ 0.1f, [this, IconSubsystem, ExpectHeld]()
	{
		IconSubsystem->Release(IconTestSecondHandle);
		ReportIconCase(Tag, TEXT("second released"), ExpectHeld);
	} });
	SequenceSteps.Add({ MinTime, [this, ExpectHidden]() { ReportIconCase(Tag, TEXT("after the minimum display time"), ExpectHidden); } });

	SequenceSteps.Add({ 0.5f, [this, Delay]()
	{
		GetMutableDefault<ULoadingFXSettings>()->IconShowDelay = 0.0f;
		StartIconCase(Tag, TEXT("5/7 IconShowDelay=0: the icon appears at the request"));
		GetMutableDefault<ULoadingFXSettings>()->IconShowDelay = Delay;
		ReportIconCase(Tag, TEXT("acquired"), TEXT("visible=1 requests=1, show@0.00s"));
	} });
	SequenceSteps.Add({ MinTime + 0.2f, [this, IconSubsystem, MinTime]()
	{
		IconSubsystem->Release(IconTestHandle);
		ReportIconCase(Tag, TEXT("released"), FString::Printf(TEXT("visible=0 requests=0, show@0.00s hide@%.2fs: hidden at the release"), MinTime + 0.2f));
	} });

	// A blocking load that starts within the delay: MoviePlayer takes over at once, and LogLoadingFX should report the
	// icon appearing on the loading screen when the delay is over.
	SequenceSteps.Add({ 0.5f, [this]() { StartIconCase(Tag, TEXT("6/7 blocking load within the delay: OpenLevel at 0.1 s with 2 s of simulated loading")); } });
	SequenceSteps.Add({ 0.1f, [this]()
	{
		ReportIconCase(Tag, TEXT("before OpenLevel"), TEXT("visible=0 requests=1, no events"));
		StartIconTestTravel(2.0f);
	} });
	SequenceSteps.Add({ 3.5f, [this, Delay]()
	{
		ReportIconCase(Tag, TEXT("after the load"), FString::Printf(TEXT("visible=1 requests=1, show once the game thread was back: on the loading screen since %.2fs"), Delay));
	} });
	SequenceSteps.Add({ 0.2f, [this, IconSubsystem]()
	{
		IconSubsystem->Release(IconTestHandle);
		ReportIconCase(Tag, TEXT("released"), TEXT("visible=0 requests=0: hidden at the release, the minimum display time is over"));
	} });

	// The release comes from inside LoadMap, after the delay but before the ticker could show the icon: it is shown
	// then (it was on the loading screen) and held for the rest of the minimum display time. The load is sized to end
	// between the two.
	const float ReleaseInLoadMapLoad = Delay + MinTime * 0.5f - 0.3f;
	SequenceSteps.Add({ 0.5f, [this, ReleaseInLoadMapLoad]()
	{
		StartIconCase(Tag, FString::Printf(TEXT("7/7 release inside LoadMap after the delay: OpenLevel at 0.1 s with %.2f s of simulated loading, release from PostLoadMapWithWorld"), ReleaseInLoadMapLoad));
	} });
	SequenceSteps.Add({ 0.1f, [this, ReleaseInLoadMapLoad, Delay, MinTime]()
	{
		bReleaseIconTestInLoadMap = true;
		IconTestReleaseInLoadMapExpect = FString::Printf(TEXT("visible=1 requests=0, show at the release only: held until %.2fs (if the load ended after %.2fs)"), Delay + MinTime, Delay);
		StartIconTestTravel(ReleaseInLoadMapLoad);
	} });
	SequenceSteps.Add({ Delay + MinTime + 0.3f, [this, Delay, MinTime]()
	{
		ReportIconCase(Tag, TEXT("after the minimum display time"), FString::Printf(TEXT("visible=0, show at the release, hide@%.2fs"), Delay + MinTime));
	} });

	SequenceSteps.Add({ 0.5f, [this, bQuitWhenDone]() { EndIconTest(Tag, bQuitWhenDone); } });

	StartSequence();
}

void ULoadingFXProtoSubsystem::RunLoaderTest(bool bQuitWhenDone)
{
	static const TCHAR* const Tag = TEXT("[Loader]");
	using LoadingFXProto::LoaderMaterial;

	ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();
	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	if (!Loader || !IconSubsystem)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s ULoadingFXLoaderSubsystem or ULoadingFXIconSubsystem not found"), Tag);
		return;
	}
	if (IconSubsystem->IsIconVisible() || IconSubsystem->GetRequestCount() > 0)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s the loading icon is in use: release its requests first (LoadingFX.Icon.Hide all)"), Tag);
		return;
	}

	// Bound after the Bridge, so these run before it (multicast delegates call the last bound first): the end event of
	// a sync load arrives here while the Bridge's blocking section is still on.
	if (!LoaderStartedHandle.IsValid())
	{
		LoaderStartedHandle = Loader->OnLoadStartedNative.AddUObject(this, &ThisClass::HandleLoaderLoadStarted);
		LoaderEndedHandle = Loader->OnLoadEndedNative.AddUObject(this, &ThisClass::HandleLoaderLoadEnded);
	}

	const ULoadingFXSettings* Settings = GetDefault<ULoadingFXSettings>();
	UE_LOG(LogLoadingFXProto, Display, TEXT("%s IconShowDelay=%.2fs IconMinimumDisplayTime=%.2fs, MoviePlayer enabled=%d"),
		Tag, Settings->IconShowDelay, Settings->IconMinimumDisplayTime, IsMoviePlayerEnabled() ? 1 : 0);

	TArray<FSoftObjectPath> MainPaths =
	{
		LoaderMaterial(TEXT("M_LoadingSpokes")),
		LoaderMaterial(TEXT("M_LoadingComet")),
		LoaderMaterial(TEXT("M_LoadingDotRow")),
		LoaderMaterial(TEXT("M_LoadingTimer")),
		FSoftObjectPath(LoadingFXProto::LoaderMissingPath),
		FSoftObjectPath(),
	};
	const TSharedRef<TArray<TWeakObjectPtr<UObject>>> FirstLoadAssets = MakeShared<TArray<TWeakObjectPtr<UObject>>>();

	SequenceSteps.Reset();

	SequenceSteps.Add({ 0.5f, [this, MainPaths]()
	{
		StartLoaderCase(TEXT("1/15 async: 4 materials, a missing path and a null entry"));
		LoaderHandles[0] = LoadAsyncForTest(MainPaths, TEXT("LFXProto.Loader 1"), nullptr, false);
		ReportLoaderState(TEXT("after the call"), LoaderHandles[0], TEXT("active=1 in progress=1, nothing fired inside the call"));
	} });
	SequenceSteps.Add({ 2.0f, [this, FirstLoadAssets]()
	{
		ReportLoaderState(TEXT("2 s later"), LoaderHandles[0], TEXT("active=1 in progress=0 progress=1.00 completed=1: 4 materials, null, null, one warning for the missing path"));
		*FirstLoadAssets = LoaderLoadedAssets;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   after a GC: %d of %d loaded asset(s) still in memory (expect all: the handle keeps them)"),
			Tag, LoadingFXProto::CountAlive(*FirstLoadAssets), FirstLoadAssets->Num());
	} });

	SequenceSteps.Add({ 0.2f, [this]()
	{
		StartLoaderCase(TEXT("2/15 async: a material that is already loaded (held by load 1)"));
		LoaderHandles[1] = LoadAsyncForTest({ LoaderMaterial(TEXT("M_LoadingSpokes")) }, TEXT("LFXProto.Loader 2"), nullptr, false);
		ReportLoaderState(TEXT("after the call"), LoaderHandles[1], TEXT("in progress=1: it completes on a later frame, not inside the call"));
	} });

	SequenceSteps.Add({ 0.5f, [this, Loader, FirstLoadAssets]()
	{
		StartLoaderCase(TEXT("3/15 release loads 1 and 2, then GC"));
		FLoadingFXLoadHandle StaleCopy = LoaderHandles[0];
		const bool bReleased1 = Loader->Release(LoaderHandles[0]);
		const bool bReleased2 = Loader->Release(LoaderHandles[1]);
		const bool bReleasedStale = Loader->Release(StaleCopy);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   released=%d,%d stale copy=%d; %d of %d asset(s) of load 1 still in memory (expect 1,1 0 with a warning; 0: unloaded)"),
			Tag, bReleased1 ? 1 : 0, bReleased2 ? 1 : 0, bReleasedStale ? 1 : 0, LoadingFXProto::CountAlive(*FirstLoadAssets), FirstLoadAssets->Num());
	} });

	SequenceSteps.Add({ 0.5f, [this]()
	{
		StartLoaderCase(TEXT("4/15 async: empty request"));
		LoaderHandles[0] = LoadAsyncForTest({}, TEXT("LFXProto.Loader 4"), nullptr, false);
	} });

	SequenceSteps.Add({ 0.5f, [this, Loader]()
	{
		ReportLoaderState(TEXT("0.5 s later"), LoaderHandles[0], TEXT("active=1 in progress=0 completed=1: (none), after the call returned (on the next core ticker pass, which can be the same frame)"));
		Loader->Release(LoaderHandles[0]);

		StartLoaderCase(TEXT("5/15 async: release right after the call (cancel)"));
		LoaderHandles[0] = LoadAsyncForTest({ LoaderMaterial(TEXT("M_LoadingSegments")), LoaderMaterial(TEXT("M_LoadingHourglass")) }, TEXT("LFXProto.Loader 5"), nullptr, false);
		Loader->Release(LoaderHandles[0]);
		ReportLoaderState(TEXT("right after the release"), LoaderHandles[0], TEXT("active=0 canceled=1 completed=0"));
	} });
	SequenceSteps.Add({ 1.0f, [this]()
	{
		ReportLoaderState(TEXT("1 s later"), LoaderHandles[0], TEXT("canceled=1 completed=0: no completion after a cancel"));
	} });

	SequenceSteps.Add({ 0.2f, [this]()
	{
		StartLoaderCase(TEXT("6/15 async with an owner actor that is destroyed after the load completes"));
		AActor* Owner = GetWorld() ? GetWorld()->SpawnActor<AActor>() : nullptr;
		LoaderOwner = Owner;
		LoaderHandles[0] = LoadAsyncForTest({ LoaderMaterial(TEXT("M_LoadingDualArc")) }, TEXT("LFXProto.Loader 6"), Owner, false);
	} });
	SequenceSteps.Add({ 1.0f, [this]()
	{
		ReportLoaderState(TEXT("before the owner is destroyed"), LoaderHandles[0], TEXT("active=1 in progress=0 completed=1"));
		if (AActor* Owner = LoaderOwner.Get())
		{
			Owner->Destroy();
		}
	} });
	SequenceSteps.Add({ 0.2f, [this]()
	{
		ReportLoaderState(TEXT("0.2 s after the owner was destroyed"), LoaderHandles[0], TEXT("active=0: released by the owner watch"));
	} });

	SequenceSteps.Add({ 0.5f, [this, Loader]()
	{
		StartLoaderCase(TEXT("7/15 sync without the icon flag, icon not requested"));
		TArray<UObject*> Loaded;
		LoaderHandles[0] = Loader->LoadAssetsSync({ LoaderMaterial(TEXT("M_LoadingBoxes")) }, TEXT("LFXProto.Loader 7"), nullptr, false, Loaded);
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   returned at %.2fs: %s, active=%d (expect M_LoadingBoxes, 1; ended with blocking section=1 MoviePlayer playing=0)"),
			Tag, LoaderCaseSeconds(), *LoadingFXProto::DescribeObjects(Loaded), Loader->IsHandleActive(LoaderHandles[0]) ? 1 : 0);
		Loader->Release(LoaderHandles[0]);
	} });

	SequenceSteps.Add({ 0.5f, [this, Loader, IconSubsystem]()
	{
		StartLoaderCase(TEXT("8/15 sync without the icon flag while the icon is visible, +1.5 s simulated"));
		LoaderIconHandle = LoadingFXProto::AcquireWithoutShowDelay(*IconSubsystem, TEXT("LFXProto.Loader 8"));
		LoaderSimulatedSyncSeconds = 1.5f;
		TArray<UObject*> Loaded;
		LoaderHandles[0] = Loader->LoadAssetsSync({ LoaderMaterial(TEXT("M_LoadingDotGrid")) }, TEXT("LFXProto.Loader 8"), nullptr, false, Loaded);
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   returned at %.2fs: %s (expect M_LoadingDotGrid after ~1.5 s; ended with blocking section=1 MoviePlayer playing=1)"),
			Tag, LoaderCaseSeconds(), *LoadingFXProto::DescribeObjects(Loaded));
		IconSubsystem->Release(LoaderIconHandle);
		Loader->Release(LoaderHandles[0]);
	} });

	SequenceSteps.Add({ 0.5f, [this, Loader, IconSubsystem]()
	{
		StartLoaderCase(TEXT("9/15 sync with the icon flag, icon not requested before, +1.5 s simulated"));
		LoaderSimulatedSyncSeconds = 1.5f;
		TArray<UObject*> Loaded;
		LoaderHandles[0] = Loader->LoadAssetsSync({ LoaderMaterial(TEXT("M_LoadingArc")) }, TEXT("LFXProto.Loader 9"), nullptr, true, Loaded);
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   returned at %.2fs: %s, icon visible=%d requests=%d (expect M_LoadingArc; requests=0, the Bridge released its request; ended with blocking section=1 MoviePlayer playing=1 requests=1)"),
			Tag, LoaderCaseSeconds(), *LoadingFXProto::DescribeObjects(Loaded), IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount());
		Loader->Release(LoaderHandles[0]);
	} });

	SequenceSteps.Add({ 1.0f, [this, IconSubsystem]()
	{
		StartLoaderCase(TEXT("10/15 async with the icon flag"));
		LoaderHandles[0] = LoadAsyncForTest({ LoaderMaterial(TEXT("M_LoadingSegments")) }, TEXT("LFXProto.Loader 10"), nullptr, true);
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   icon requests=%d right after the call (expect 1; 0 by the completion)"), Tag, IconSubsystem->GetRequestCount());
	} });
	SequenceSteps.Add({ 1.0f, [this, Loader]()
	{
		Loader->Release(LoaderHandles[0]);

		StartLoaderCase(TEXT("11/15 Blueprint sync: one asset and two classes (a Blueprint class and a native class)"));
		const TArray<TSoftObjectPtr<UObject>> Assets = { TSoftObjectPtr<UObject>(LoaderMaterial(TEXT("M_LoadingComet"))) };
		const TArray<TSoftClassPtr<UObject>> Classes =
		{
			TSoftClassPtr<UObject>(FSoftObjectPath(LoadingFXProto::LoaderBlueprintClassPath)),
			TSoftClassPtr<UObject>(FSoftObjectPath(AActor::StaticClass())),
		};
		TArray<UObject*> LoadedAssets;
		TArray<UClass*> LoadedClasses;
		LoaderHandles[0] = Loader->K2_LoadAssetsSync(Assets, Classes, TEXT("LFXProto.Loader 11"), this, false, LoadedAssets, LoadedClasses);
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   assets: %s / classes: %s (expect M_LoadingComet / BP_Sky_Sphere_C, Actor)"),
			Tag, *LoadingFXProto::DescribeObjects(LoadedAssets), *LoadingFXProto::DescribeObjects(LoadedClasses));
		Loader->Release(LoaderHandles[0]);
	} });

	SequenceSteps.Add({ 0.5f, [this]()
	{
		StartLoaderCase(TEXT("12/15 Load Assets Async action: one asset and one class, owned by this subsystem"));
		ULoadingFXLoadAssetsAsyncAction* Action = ULoadingFXLoadAssetsAsyncAction::LoadAssetsAsync(GetGameInstance(),
			{ TSoftObjectPtr<UObject>(LoaderMaterial(TEXT("M_LoadingDotRow"))) },
			{ TSoftClassPtr<UObject>(FSoftObjectPath(LoadingFXProto::LoaderBlueprintClassPath)) },
			TEXT("LFXProto.Loader 12"), this, false);
		Action->OnProgress.AddDynamic(this, &ThisClass::HandleLoaderActionProgress);
		Action->OnCompleted.AddDynamic(this, &ThisClass::HandleLoaderActionCompleted);
		Action->OnCanceled.AddDynamic(this, &ThisClass::HandleLoaderActionCanceled);
		bLoaderInsideCall = true;
		Action->Activate();
		bLoaderInsideCall = false;
	} });

	SequenceSteps.Add({ 1.0f, [this]()
	{
		StartLoaderCase(TEXT("13/15 Load Assets Async action canceled right after activation"));
		ULoadingFXLoadAssetsAsyncAction* Action = ULoadingFXLoadAssetsAsyncAction::LoadAssetsAsync(GetGameInstance(),
			{ TSoftObjectPtr<UObject>(LoaderMaterial(TEXT("M_LoadingHourglass"))) }, {}, TEXT("LFXProto.Loader 13"), this, false);
		Action->OnProgress.AddDynamic(this, &ThisClass::HandleLoaderActionProgress);
		Action->OnCompleted.AddDynamic(this, &ThisClass::HandleLoaderActionCompleted);
		Action->OnCanceled.AddDynamic(this, &ThisClass::HandleLoaderActionCanceled);
		Action->Activate();
		Action->Cancel();
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   right after Cancel: canceled=%d completed=%d active=%d (expect 1, 0, and 1 in 5.5 or 0 from 5.8 on: whether SetReadyToDestroy clears the registration)"),
			Tag, LoaderCanceledCount, LoaderCompletedCount, Action->IsActive() ? 1 : 0);
	} });

	SequenceSteps.Add({ 1.0f, [this, Loader]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   1 s later: canceled=%d completed=%d (expect 1, 0). Active loads (expect one: load 12, owned by this subsystem):"),
			Tag, LoaderCanceledCount, LoaderCompletedCount);
		Loader->DumpLoads();
		Loader->ReleaseAll();
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   after ReleaseAll (expect none):"), Tag);
		Loader->DumpLoads();
	} });

	// Issue #32: with no load left, the listener's ReleaseAll releases only the load of the call.
	SequenceSteps.Add({ 0.5f, [this, Loader, IconSubsystem]()
	{
		StartLoaderCase(TEXT("14/15 async with the icon flag, released from the icon's show event inside the call (no show delay)"));
		LoadingFXProto::CallWithLoadsReleasedOnIconShow(*IconSubsystem, *Loader, [this]()
		{
			LoaderHandles[0] = LoadAsyncForTest({ LoaderMaterial(TEXT("M_LoadingGooey")) }, TEXT("LFXProto.Loader 14"), nullptr, true);
		});
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   after the call: active=%d canceled=%d, icon visible=%d requests=%d, blocking section=%d (expect 0, 0, 0 0, 0: the Bridge released its request, and the cancel callback waits for a later tick)"),
			Tag, Loader->IsHandleActive(LoaderHandles[0]) ? 1 : 0, LoaderCanceledCount, IconSubsystem->IsIconVisible() ? 1 : 0,
			IconSubsystem->GetRequestCount(), IconSubsystem->IsInBlockingSection() ? 1 : 0);
	} });
	SequenceSteps.Add({ 0.5f, [this]()
	{
		ReportLoaderState(TEXT("0.5 s later"), LoaderHandles[0], TEXT("active=0 completed=0 canceled=1: canceled once, not inside the call"));
	} });

	SequenceSteps.Add({ 0.2f, [this, Loader, IconSubsystem]()
	{
		StartLoaderCase(TEXT("15/15 sync with the icon flag, released from the icon's show event inside the call (no show delay)"));
		TArray<UObject*> Loaded;
		LoadingFXProto::CallWithLoadsReleasedOnIconShow(*IconSubsystem, *Loader, [this, Loader, &Loaded]()
		{
			LoaderHandles[0] = Loader->LoadAssetsSync({ LoaderMaterial(TEXT("M_LoadingMorph")) }, TEXT("LFXProto.Loader 15"), nullptr, true, Loaded);
		});
		const IGameMoviePlayer* MoviePlayer = GetMoviePlayer();
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   returned at %.2fs: handle valid=%d, %s, icon visible=%d requests=%d, blocking section=%d MoviePlayer playing=%d (expect 0, null, 0 0, 0 0: no section for the released load, so no end-of-frame warning follows)"),
			Tag, LoaderCaseSeconds(), LoaderHandles[0].IsValid() ? 1 : 0, *LoadingFXProto::DescribeObjects(Loaded), IconSubsystem->IsIconVisible() ? 1 : 0,
			IconSubsystem->GetRequestCount(), IconSubsystem->IsInBlockingSection() ? 1 : 0, MoviePlayer && MoviePlayer->IsMovieCurrentlyPlaying() ? 1 : 0);
	} });

	SequenceSteps.Add({ 0.5f, [this, Loader, IconSubsystem, bQuitWhenDone]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s   icon requests=%d, blocking section=%d (expect 0, 0). Active loads (expect none):"),
			Tag, IconSubsystem->GetRequestCount(), IconSubsystem->IsInBlockingSection() ? 1 : 0);
		Loader->DumpLoads();

		Loader->OnLoadStartedNative.Remove(LoaderStartedHandle);
		Loader->OnLoadEndedNative.Remove(LoaderEndedHandle);
		LoaderStartedHandle.Reset();
		LoaderEndedHandle.Reset();
		UE_LOG(LogLoadingFXProto, Display, TEXT("%s finished"), Tag);
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, Tag);
		}
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::StartLoaderCase(const FString& Description)
{
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader] %s"), *Description);
	LoaderCaseStartSeconds = FPlatformTime::Seconds();
	LoaderCaseStartFrame = GFrameCounter;
	LoaderCompletedCount = 0;
	LoaderCanceledCount = 0;
}

double ULoadingFXProtoSubsystem::LoaderCaseSeconds() const
{
	return FPlatformTime::Seconds() - LoaderCaseStartSeconds;
}

FLoadingFXLoadHandle ULoadingFXProtoSubsystem::LoadAsyncForTest(const TArray<FSoftObjectPath>& Paths, FName Reason, UObject* Owner, bool bShowLoadingIcon)
{
	ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();

	bLoaderInsideCall = true;
	const FLoadingFXLoadHandle Handle = Loader->LoadAssetsAsync(Paths, Reason, Owner, bShowLoadingIcon,
		FLoadingFXLoadCompleted::CreateWeakLambda(this, [this, Reason](FLoadingFXLoadHandle, const TArray<UObject*>& LoadedAssets)
		{
			++LoaderCompletedCount;
			LoaderLoadedAssets.Reset();
			for (UObject* Object : LoadedAssets)
			{
				if (Object)
				{
					LoaderLoadedAssets.Add(Object);
				}
			}
			const ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   '%s' completed at %.2fs (frame +%llu, inside the call=%d): %s; icon requests=%d"),
				*Reason.ToString(), LoaderCaseSeconds(), GFrameCounter - LoaderCaseStartFrame, bLoaderInsideCall ? 1 : 0,
				*LoadingFXProto::DescribeObjects(LoadedAssets), IconSubsystem ? IconSubsystem->GetRequestCount() : -1);
		}),
		FLoadingFXLoadProgressChanged::CreateWeakLambda(this, [this, Reason](FLoadingFXLoadHandle, float Progress)
		{
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   '%s' progress %.2f at %.2fs (inside the call=%d)"),
				*Reason.ToString(), Progress, LoaderCaseSeconds(), bLoaderInsideCall ? 1 : 0);
		}),
		FLoadingFXLoadCanceled::CreateWeakLambda(this, [this, Reason](FLoadingFXLoadHandle)
		{
			++LoaderCanceledCount;
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   '%s' canceled at %.2fs (inside the call=%d)"),
				*Reason.ToString(), LoaderCaseSeconds(), bLoaderInsideCall ? 1 : 0);
		}));
	bLoaderInsideCall = false;
	return Handle;
}

void ULoadingFXProtoSubsystem::ReportLoaderState(const TCHAR* Step, const FLoadingFXLoadHandle& Handle, const FString& Expect) const
{
	const ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   %s at %.2fs: active=%d in progress=%d progress=%.2f completed=%d canceled=%d (expect %s)"),
		Step, LoaderCaseSeconds(), Loader->IsHandleActive(Handle) ? 1 : 0, Loader->IsLoadInProgress(Handle) ? 1 : 0, Loader->GetLoadProgress(Handle),
		LoaderCompletedCount, LoaderCanceledCount, *Expect);
}

void ULoadingFXProtoSubsystem::HandleLoaderLoadStarted(const FLoadingFXLoadInfo& Info)
{
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   '%s' started at %.2fs (sync=%d icon=%d)"),
		*Info.Reason.ToString(), LoaderCaseSeconds(), Info.bSync ? 1 : 0, Info.bShowLoadingIcon ? 1 : 0);
}

void ULoadingFXProtoSubsystem::HandleLoaderLoadEnded(const FLoadingFXLoadInfo& Info)
{
	const ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	const IGameMoviePlayer* MoviePlayer = GetMoviePlayer();
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   '%s' ended at %.2fs (canceled=%d sync=%d): blocking section=%d MoviePlayer playing=%d icon visible=%d requests=%d"),
		*Info.Reason.ToString(), LoaderCaseSeconds(), Info.bCanceled ? 1 : 0, Info.bSync ? 1 : 0,
		IconSubsystem && IconSubsystem->IsInBlockingSection() ? 1 : 0, MoviePlayer && MoviePlayer->IsMovieCurrentlyPlaying() ? 1 : 0,
		IconSubsystem && IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem ? IconSubsystem->GetRequestCount() : -1);

	if (Info.bSync && LoaderSimulatedSyncSeconds > 0.0f)
	{
		const float Seconds = LoaderSimulatedSyncSeconds;
		LoaderSimulatedSyncSeconds = 0.0f;
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   simulating +%.1fs of loading inside the sync load (watch the icon)"), Seconds);
		SimulateBlockingWork(Seconds, false);
	}
}

void ULoadingFXProtoSubsystem::HandleLoaderActionProgress(FLoadingFXLoadHandle Handle, float Progress, const TArray<UObject*>& LoadedAssets, const TArray<UClass*>& LoadedClasses)
{
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   action On Progress %.2f at %.2fs (inside Activate=%d)"), Progress, LoaderCaseSeconds(), bLoaderInsideCall ? 1 : 0);
}

void ULoadingFXProtoSubsystem::HandleLoaderActionCompleted(FLoadingFXLoadHandle Handle, float Progress, const TArray<UObject*>& LoadedAssets, const TArray<UClass*>& LoadedClasses)
{
	++LoaderCompletedCount;
	const ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   action On Completed at %.2fs: progress %.2f, assets: %s / classes: %s, handle active=%d (expect M_LoadingDotRow / BP_Sky_Sphere_C, 1)"),
		LoaderCaseSeconds(), Progress, *LoadingFXProto::DescribeObjects(LoadedAssets), *LoadingFXProto::DescribeObjects(LoadedClasses), Loader->IsHandleActive(Handle) ? 1 : 0);
}

void ULoadingFXProtoSubsystem::HandleLoaderActionCanceled(FLoadingFXLoadHandle Handle, float Progress, const TArray<UObject*>& LoadedAssets, const TArray<UClass*>& LoadedClasses)
{
	++LoaderCanceledCount;
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Loader]   action On Canceled at %.2fs: progress %.2f"), LoaderCaseSeconds(), Progress);
}

void ULoadingFXProtoSubsystem::RunBlockingSectionTest(bool bQuitWhenDone)
{
	static const TCHAR* const Tag = TEXT("[Section]");

	ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();
	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	if (!Loader || !IconSubsystem || !GetWorld())
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s ULoadingFXLoaderSubsystem, ULoadingFXIconSubsystem or the world not found"), Tag);
		return;
	}
	if (IconSubsystem->IsIconVisible() || IconSubsystem->GetRequestCount() > 0 || IconSubsystem->IsInBlockingSection())
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s the loading icon is in use: release its requests first (LoadingFX.Icon.Hide all)"), Tag);
		return;
	}
	UE_LOG(LogLoadingFXProto, Display, TEXT("%s MoviePlayer enabled=%d (expect 1: run with -game)"), Tag, IsMoviePlayerEnabled() ? 1 : 0);

	SequenceSteps.Reset();

	SequenceSteps.Add({ 0.5f, [this, IconSubsystem]()
	{
		StartSectionCase(TEXT("1/14 the Blueprint entry points"));
		for (const TCHAR* Name : { TEXT("BeginBlockingSection"), TEXT("EndBlockingSection"), TEXT("IsInBlockingSection") })
		{
			const UFunction* Function = IconSubsystem->FindFunction(Name);
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Section]   %s: UFunction=%d BlueprintCallable=%d BlueprintPure=%d"), Name, Function ? 1 : 0,
				Function && Function->HasAnyFunctionFlags(FUNC_BlueprintCallable) ? 1 : 0, Function && Function->HasAnyFunctionFlags(FUNC_BlueprintPure) ? 1 : 0);
		}
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Section]   (expect 1 1 0, 1 1 0, 1 1 1)"));
	} });

	SequenceSteps.Add({ 0.5f, [this, IconSubsystem]()
	{
		StartSectionCase(TEXT("2/14 Begin / End in the world tick, icon visible, 1.5 s of blocking work"));
		SectionIconHandle = LoadingFXProto::AcquireWithoutShowDelay(*IconSubsystem, TEXT("LFXProto.BlockingSection"));
		RunInWorldTick([this]()
		{
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section2"));
			ReportSectionState(TEXT("after Begin"), TEXT("in section=1 MoviePlayer playing=1"));
			SimulateBlockingWork(1.5f, false);
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("after End"), TEXT("in section=0 MoviePlayer playing=0, about 1.5 s after the case started"));
		});
	} });

	SequenceSteps.Add({ 2.5f, [this]()
	{
		StartSectionCase(TEXT("3/14 Begin without End in the world tick (a Blueprint path that skips End), 0.5 s of blocking work"));
		RunInWorldTick([this]()
		{
			SectionCaseStartFrame = GFrameCounter;
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section3"));
			SimulateBlockingWork(0.5f, false);
			ReportSectionState(TEXT("returning without End"), TEXT("in section=1 MoviePlayer playing=1; the plugin warns at the end of this frame"));
			RunInWorldTick([this]()
			{
				ReportSectionState(TEXT("in the next world tick"), TEXT("frame +1: in section=0 MoviePlayer playing=0"));
			});
		});
	} });

	SequenceSteps.Add({ 1.5f, [this]()
	{
		StartSectionCase(TEXT("4/14 the next section takes over again, 1 s of blocking work"));
		RunInWorldTick([this]()
		{
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section4"));
			ReportSectionState(TEXT("after Begin"), TEXT("in section=1 MoviePlayer playing=1 (0 would mean case 3 left the section open)"));
			SimulateBlockingWork(1.0f, false);
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("after End"), TEXT("in section=0 MoviePlayer playing=0"));
		});
	} });

	SequenceSteps.Add({ 2.0f, [this]()
	{
		StartSectionCase(TEXT("5/14 Begin without End after the engine tick (a core ticker), 0.3 s of blocking work"));
		CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section5"));
		SimulateBlockingWork(0.3f, false);
		ReportSectionState(TEXT("returning without End"), TEXT("in section=1 MoviePlayer playing=1; the plugin warns and stops MoviePlayer at the end of this frame"));
		RunInWorldTick([this]()
		{
			ReportSectionState(TEXT("in the next world tick"), TEXT("frame +1: in section=0 MoviePlayer playing=0"));
		});
	} });

	SequenceSteps.Add({ 1.0f, [this, Loader]()
	{
		StartSectionCase(TEXT("6/14 a sync load through the loader nested in a section, then an End too many"));
		RunInWorldTick([this, Loader]()
		{
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section6"));
			TArray<UObject*> Loaded;
			FLoadingFXLoadHandle Handle = Loader->LoadAssetsSync({ LoadingFXProto::LoaderMaterial(TEXT("M_LoadingRipple")) }, TEXT("LFXProto.Section6Load"), nullptr, false, Loaded);
			ReportSectionState(*FString::Printf(TEXT("after the nested sync load (%s)"), *LoadingFXProto::DescribeObjects(Loaded)),
				TEXT("M_LoadingRipple; in section=1 MoviePlayer playing=1: only the outer section stops it"));
			SimulateBlockingWork(0.5f, false);
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("after End"), TEXT("in section=0 MoviePlayer playing=0"));
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("after a second End"), TEXT("in section=0, with the plugin's warning about an End without a Begin"));
			Loader->Release(Handle);
		});
	} });

	SequenceSteps.Add({ 1.5f, [this]()
	{
		StartSectionCase(TEXT("7/14 Begin / End inside a button's OnClicked (Slate input routing), 1 s of blocking work"));
		ShowSectionButton();
	} });
	SequenceSteps.Add({ 0.5f, [this]()
	{
		ClickSectionButton();
		ReportSectionState(*FString::Printf(TEXT("after the click (OnClicked ran %d time(s))"), SectionButtonClicks), TEXT("OnClicked ran 1 time; in section=0 MoviePlayer playing=0"));
	} });
	SequenceSteps.Add({ 0.5f, [this]()
	{
		// MoviePlayer hands every user's focus to its own screen when it stops, and the engine then focuses the game viewport.
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Section]   0.5 s after the click: focus on %s (expect SButton (the button): the section gave the focus back)"),
			*LoadingFXProto::DescribeFocus(SectionButton));
	} });

	SequenceSteps.Add({ 1.5f, [this]()
	{
		StartSectionCase(TEXT("8/14 Begin / End on a mouse press posted to the Windows message queue, as a real click arrives, 1 s of blocking work"));
		RunOnPostedMousePress([this]()
		{
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Section]   on the press: Slate ticking=%d (expect 0)"), FSlateApplication::Get().IsTicking() ? 1 : 0);
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section8"));
			ReportSectionState(TEXT("on the press, after Begin"), TEXT("in section=1 MoviePlayer playing=1"));
			SimulateBlockingWork(1.0f, false);
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("on the press, after End"), TEXT("in section=0 MoviePlayer playing=0"));
		});
	} });

	SequenceSteps.Add({ 2.0f, [this]()
	{
		StartSectionCase(TEXT("9/14 Begin / End in a widget's Tick (inside FSlateApplication::Tick), 1 s of blocking work"));
		RunInWidgetTick([this]()
		{
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section9"));
			ReportSectionState(TEXT("in Tick, after Begin"), TEXT("in section=1 MoviePlayer playing=0, with the plugin's warning about the Slate tick"));
			SimulateBlockingWork(1.0f, false);
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("in Tick, after End"), TEXT("in section=0 MoviePlayer playing=0, about 1 s after the case started"));
		});
	} });

	SequenceSteps.Add({ 2.0f, [this, Loader]()
	{
		StartSectionCase(TEXT("10/14 a sync load with the icon in a widget's Tick"));
		RunInWidgetTick([this, Loader]()
		{
			TArray<UObject*> Loaded;
			FLoadingFXLoadHandle Handle = Loader->LoadAssetsSync({ LoadingFXProto::LoaderMaterial(TEXT("M_LoadingMorph")) }, TEXT("LFXProto.Section10Load"), nullptr, true, Loaded);
			ReportSectionState(*FString::Printf(TEXT("after the sync load (%s)"), *LoadingFXProto::DescribeObjects(Loaded)),
				TEXT("M_LoadingMorph; in section=0 MoviePlayer playing=0, with the plugin's warning about the Slate tick"));
			Loader->Release(Handle);
		});
	} });

	SequenceSteps.Add({ 1.0f, [this]()
	{
		StartSectionCase(TEXT("11/14 Begin / End in a Slate post tick callback, 0.5 s of blocking work"));
		bSectionPostTickDone = false;
		SectionPostTickHandle = FSlateApplication::Get().OnPostTick().AddWeakLambda(this, [this](float)
		{
			if (bSectionPostTickDone)
			{
				return;
			}
			bSectionPostTickDone = true;
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section11"));
			ReportSectionState(TEXT("in the callback, after Begin"), TEXT("in section=1 MoviePlayer playing=0, with the plugin's warning about the Slate tick"));
			SimulateBlockingWork(0.5f, false);
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("in the callback, after End"), TEXT("in section=0 MoviePlayer playing=0"));
		});
	} });

	SequenceSteps.Add({ 1.5f, [this]()
	{
		FSlateApplication::Get().OnPostTick().Remove(SectionPostTickHandle);
		StartSectionCase(TEXT("12/14 a section outside the Slate tick takes over again, 0.5 s of blocking work"));
		RunInWorldTick([this]()
		{
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section12"));
			ReportSectionState(TEXT("after Begin"), TEXT("in section=1 MoviePlayer playing=1"));
			SimulateBlockingWork(0.5f, false);
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("after End"), TEXT("in section=0 MoviePlayer playing=0"));
		});
	} });

	SequenceSteps.Add({ 1.0f, [this, IconSubsystem]() { IconSubsystem->Release(SectionIconHandle); } });
	SequenceSteps.Add({ 1.5f, [this, Loader, IconSubsystem]()
	{
		StartSectionCase(TEXT("13/14 a section begun without the icon, with two sync loads in it: one with the icon (+1 s simulated), one without"));
		RunInWorldTick([this, Loader, IconSubsystem]()
		{
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section13"));
			ReportSectionState(*FString::Printf(TEXT("after Begin (icon requests=%d)"), IconSubsystem->GetRequestCount()), TEXT("requests=0; in section=1 MoviePlayer playing=0: no icon, no loading screen"));

			// Bound after the Bridge, so it runs before the Bridge ends its section.
			const FDelegateHandle EndedHandle = Loader->OnLoadEndedNative.AddWeakLambda(this, [this](const FLoadingFXLoadInfo& Info)
			{
				ReportSectionState(*FString::Printf(TEXT("at the end of '%s'"), *Info.Reason.ToString()), Info.bShowLoadingIcon
					? TEXT("in section=1 MoviePlayer playing=1: the load asked for the icon (0 before the fix)")
					: TEXT("in section=1 MoviePlayer playing=0: nobody asked for the icon"));
				if (Info.bShowLoadingIcon)
				{
					SimulateBlockingWork(1.0f, false);
				}
			});
			TArray<UObject*> Loaded;
			FLoadingFXLoadHandle WithIcon = Loader->LoadAssetsSync({ LoadingFXProto::LoaderMaterial(TEXT("M_LoadingRadar")) }, TEXT("LFXProto.Section13Icon"), nullptr, true, Loaded);
			ReportSectionState(*FString::Printf(TEXT("after the load with the icon (icon requests=%d)"), IconSubsystem->GetRequestCount()),
				TEXT("requests=0; in section=1 MoviePlayer playing=0, about 1 s after the case started: the load's own section stopped it"));

			// The icon, on the loading screen since the show delay ended, is held for the minimum display time and would
			// carry the next section too: put it away first.
			ULoadingFXSettings* Settings = GetMutableDefault<ULoadingFXSettings>();
			const float SavedMinimumDisplayTime = Settings->IconMinimumDisplayTime;
			Settings->IconMinimumDisplayTime = 0.0f;
			FLoadingFXIconHandle Temporary = IconSubsystem->Acquire(TEXT("LFXProto.Section13"));
			IconSubsystem->Release(Temporary);
			Settings->IconMinimumDisplayTime = SavedMinimumDisplayTime;

			FLoadingFXLoadHandle WithoutIcon = Loader->LoadAssetsSync({ LoadingFXProto::LoaderMaterial(TEXT("M_LoadingRadar")) }, TEXT("LFXProto.Section13Plain"), nullptr, false, Loaded);
			Loader->OnLoadEndedNative.Remove(EndedHandle);
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("after End"), TEXT("in section=0 MoviePlayer playing=0"));
			Loader->Release(WithIcon);
			Loader->Release(WithoutIcon);
		});
	} });

	SequenceSteps.Add({ 2.0f, [this, IconSubsystem]()
	{
		StartSectionCase(TEXT("14/14 two nested sections, the icon acquired between them, neither ended (a core ticker), 0.3 s of blocking work"));
		CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section14Outer"));
		SectionIconHandle = LoadingFXProto::AcquireWithoutShowDelay(*IconSubsystem, TEXT("LFXProto.BlockingSection"));
		CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section14Inner"));
		SimulateBlockingWork(0.3f, false);
		ReportSectionState(TEXT("returning without End"), TEXT("in section=1 MoviePlayer playing=1; the plugin warns once (depth 2) and stops MoviePlayer at the end of this frame"));
		RunInWorldTick([this, IconSubsystem]()
		{
			ReportSectionState(TEXT("in the next world tick"), TEXT("frame +1: in section=0 MoviePlayer playing=0"));
			IconSubsystem->Release(SectionIconHandle);
		});
	} });

	SequenceSteps.Add({ 2.0f, [this, bQuitWhenDone]()
	{
		HideSectionButton();
		HideSectionTickWidget();
		if (SectionMousePress.IsValid())
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(SectionMousePress);
			SectionMousePress.Reset();
		}
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Section] finished"));
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("[Section]"));
		}
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::RunRemoveAllWidgetsTest(bool bQuitWhenDone)
{
	static const TCHAR* const Tag = TEXT("[RemoveAll]");

	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	if (!IconSubsystem || !GetWorld())
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s ULoadingFXIconSubsystem or the world not found"), Tag);
		return;
	}
	if (IconSubsystem->IsIconVisible() || IconSubsystem->GetRequestCount() > 0)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s the loading icon is in use: release its requests first (LoadingFX.Icon.Hide all)"), Tag);
		return;
	}

	// The icon's widgets in the game window's tree: the only way to see from outside whether it is in the viewport.
	const auto Report = [this, IconSubsystem](const TCHAR* Step, const TCHAR* Expect)
	{
		UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
		const TSharedPtr<SWindow> Window = ViewportClient ? ViewportClient->GetWindow() : nullptr;
		const int32 IconWidgets = Window.IsValid() ? LoadingFXProto::CountWidgetsOfType(Window.ToSharedRef(), TEXT("SLoadingFXSpinner")) : -1;
		UE_LOG(LogLoadingFXProto, Display, TEXT("[RemoveAll]   %s: icon widgets in the game window=%d, IsIconVisible=%d, requests=%d (expect %s)"),
			Step, IconWidgets, IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount(), Expect);
	};

	SequenceSteps.Reset();

	SequenceSteps.Add({ 0.5f, [this, IconSubsystem]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[RemoveAll] the Remove All Widgets node while the loading icon is shown"));
		IconTestHandle = LoadingFXProto::AcquireWithoutShowDelay(*IconSubsystem, TEXT("LFXProto.RemoveAllWidgets"));
	} });

	SequenceSteps.Add({ 0.5f, [this, Report]()
	{
		Report(TEXT("after Acquire"), TEXT("1, 1, 1"));
		UWidgetLayoutLibrary::RemoveAllWidgets(GetWorld());
		Report(TEXT("right after Remove All Widgets"), TEXT("0, 1, 1: the node clears every viewport widget"));
	} });

	SequenceSteps.Add({ 0.5f, [this, Report]()
	{
		Report(TEXT("0.5 s later"), TEXT("1, 1, 1: the icon is back, as its request is still active"));
		UWidgetLayoutLibrary::RemoveAllWidgets(GetWorld());
	} });

	SequenceSteps.Add({ 0.5f, [this, IconSubsystem, Report]()
	{
		Report(TEXT("0.5 s after a second Remove All Widgets"), TEXT("1, 1, 1"));
		IconSubsystem->Release(IconTestHandle);
	} });

	SequenceSteps.Add({ 1.5f, [this, IconSubsystem, Report]()
	{
		Report(TEXT("after the release and the minimum display time"), TEXT("0, 0, 0"));
		IconTestHandle = LoadingFXProto::AcquireWithoutShowDelay(*IconSubsystem, TEXT("LFXProto.RemoveAllWidgets"));
	} });

	SequenceSteps.Add({ 0.5f, [this, IconSubsystem, Report, bQuitWhenDone]()
	{
		Report(TEXT("after the next Acquire"), TEXT("1, 1, 1"));
		IconSubsystem->Release(IconTestHandle);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[RemoveAll] finished"));
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("[RemoveAll]"));
		}
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::RunHandlesTest(bool bQuitWhenDone)
{
	static const TCHAR* const Tag = TEXT("[Handles]");

	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();
	if (!IconSubsystem || !Loader)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s ULoadingFXIconSubsystem or ULoadingFXLoaderSubsystem not found"), Tag);
		return;
	}
	if (IconSubsystem->IsIconVisible() || IconSubsystem->GetRequestCount() > 0)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s the loading icon is in use: release its requests first (LoadingFX.Icon.Hide all)"), Tag);
		return;
	}

	SequenceSteps.Reset();

	// Issue #33: Release takes the handle by reference, and a callback it sets off may store a new handle in the same
	// variable, as a Blueprint that starts again from an event does. That new handle must survive the Release.
	SequenceSteps.Add({ 0.5f, [this, IconSubsystem]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Handles] 1/2 loading icon: a listener of the hide event acquires again into the variable being released"));
		HandlesTestIconHandle = LoadingFXProto::AcquireWithoutShowDelay(*IconSubsystem, TEXT("LFXProto.Handles Old"));
		const FLoadingFXIconHandle OldHandle = HandlesTestIconHandle;

		bool bAcquiredAgain = false;
		const FDelegateHandle ListenerHandle = IconSubsystem->OnVisibilityChangedNative.AddLambda([this, IconSubsystem, &bAcquiredAgain](bool bVisible)
		{
			if (!bVisible && !bAcquiredAgain)
			{
				bAcquiredAgain = true;
				HandlesTestIconHandle = IconSubsystem->Acquire(TEXT("LFXProto.Handles New"));
				UE_LOG(LogLoadingFXProto, Display, TEXT("[Handles]   the icon hid inside Release: acquired again into the same variable"));
			}
		});

		// Without a minimum display time the last release hides the icon at once, inside the call.
		ULoadingFXSettings* Settings = GetMutableDefault<ULoadingFXSettings>();
		const float SavedMinimumDisplayTime = Settings->IconMinimumDisplayTime;
		Settings->IconMinimumDisplayTime = 0.0f;
		const bool bReleased = IconSubsystem->Release(HandlesTestIconHandle);
		Settings->IconMinimumDisplayTime = SavedMinimumDisplayTime;
		IconSubsystem->OnVisibilityChangedNative.Remove(ListenerHandle);

		UE_LOG(LogLoadingFXProto, Display, TEXT("[Handles]   after Release: returned=%d, acquired again=%d, old request active=%d, variable valid=%d, variable active=%d, requests=%d (expect 1, 1, 0, 1, 1, 1; the variable read 0, 0 before the fix)"),
			bReleased ? 1 : 0, bAcquiredAgain ? 1 : 0, IconSubsystem->IsHandleActive(OldHandle) ? 1 : 0,
			HandlesTestIconHandle.IsValid() ? 1 : 0, IconSubsystem->IsHandleActive(HandlesTestIconHandle) ? 1 : 0, IconSubsystem->GetRequestCount());

		const bool bReleasedAgain = IconSubsystem->Release(HandlesTestIconHandle);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Handles]   after releasing the new request: returned=%d, variable valid=%d, requests=%d (expect 1, 0, 0)"),
			bReleasedAgain ? 1 : 0, HandlesTestIconHandle.IsValid() ? 1 : 0, IconSubsystem->GetRequestCount());
	} });

	SequenceSteps.Add({ 0.5f, [this, Loader]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Handles] 2/2 asset loader: OnCanceled loads again into the variable being released"));
		const TArray<FSoftObjectPath> Paths = { LoadingFXProto::LoaderMaterial(TEXT("M_LoadingComet")) };
		const TSharedRef<int32> CancelCount = MakeShared<int32>(0);

		HandlesTestLoadHandle = Loader->LoadAssetsAsync(Paths, TEXT("LFXProto.Handles Old"), nullptr, false,
			FLoadingFXLoadCompleted(), FLoadingFXLoadProgressChanged(),
			FLoadingFXLoadCanceled::CreateWeakLambda(this, [this, Loader, Paths, CancelCount](FLoadingFXLoadHandle)
			{
				++*CancelCount;
				HandlesTestLoadHandle = Loader->LoadAssetsAsync(Paths, TEXT("LFXProto.Handles New"), nullptr, false,
					FLoadingFXLoadCompleted(), FLoadingFXLoadProgressChanged(),
					FLoadingFXLoadCanceled::CreateWeakLambda(this, [CancelCount](FLoadingFXLoadHandle) { ++*CancelCount; }));
				UE_LOG(LogLoadingFXProto, Display, TEXT("[Handles]   the load was canceled inside Release: loaded again into the same variable"));
			}));
		const FLoadingFXLoadHandle OldHandle = HandlesTestLoadHandle;

		// Released in the frame it started, so it is still in flight and Release cancels it.
		const bool bInFlight = Loader->IsLoadInProgress(HandlesTestLoadHandle);
		const bool bReleased = Loader->Release(HandlesTestLoadHandle);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Handles]   after Release: in flight before=%d, returned=%d, canceled=%d, old load active=%d, variable valid=%d, variable active=%d (expect 1, 1, 1, 0, 1, 1; the variable read 0, 0 before the fix)"),
			bInFlight ? 1 : 0, bReleased ? 1 : 0, *CancelCount, Loader->IsHandleActive(OldHandle) ? 1 : 0,
			HandlesTestLoadHandle.IsValid() ? 1 : 0, Loader->IsHandleActive(HandlesTestLoadHandle) ? 1 : 0);

		const bool bReleasedAgain = Loader->Release(HandlesTestLoadHandle);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Handles]   after releasing the new load: returned=%d, canceled=%d, variable valid=%d (expect 1, 2, 0); no load named LFXProto.Handles below:"),
			bReleasedAgain ? 1 : 0, *CancelCount, HandlesTestLoadHandle.IsValid() ? 1 : 0);
		Loader->DumpLoads();
	} });

	SequenceSteps.Add({ 0.5f, [IconSubsystem, bQuitWhenDone]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Handles] finished: icon requests=%d (expect 0)"), IconSubsystem->GetRequestCount());
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("[Handles]"));
		}
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::LoadInChain(const TArray<FSoftObjectPath>& Paths)
{
	ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();
	Loader->LoadAssetsAsync(Paths, TEXT("LFXProto.Chain"), nullptr, false,
		FLoadingFXLoadCompleted::CreateWeakLambda(this, [this, Loader, Paths](FLoadingFXLoadHandle Handle, const TArray<UObject*>&)
		{
			Loader->Release(Handle);
			++LoadChainCount;
			LoadChainFrameCount = LoadChainFrame == GFrameCounter ? LoadChainFrameCount + 1 : 1;
			LoadChainFrame = GFrameCounter;
			LoadChainMaxPerFrame = FMath::Max(LoadChainMaxPerFrame, LoadChainFrameCount);

			// The cap only keeps the test from hanging.
			if (bLoadChainRunning && LoadChainFrameCount < 1000)
			{
				LoadInChain(Paths);
			}
		}));
}

void ULoadingFXProtoSubsystem::StartLoadsReleasingEachOther(UObject* Owner)
{
	ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();
	LoaderHandles[0] = Loader->LoadAssetsAsync({ LoadingFXProto::LoaderMaterial(TEXT("M_LoadingChase")) }, TEXT("LFXProto.CallbacksA"), Owner, false,
		FLoadingFXLoadCompleted(), FLoadingFXLoadProgressChanged(),
		FLoadingFXLoadCanceled::CreateWeakLambda(this, [this, Loader](FLoadingFXLoadHandle)
		{
			const bool bReleased = Loader->Release(LoaderHandles[1]);
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks]   load A canceled: releasing load B returned %d (expect 1)"), bReleased ? 1 : 0);
		}));
	LoaderHandles[1] = Loader->LoadAssetsAsync({ LoadingFXProto::LoaderMaterial(TEXT("M_LoadingMorph")) }, TEXT("LFXProto.CallbacksB"), Owner, false, FLoadingFXLoadCompleted());
}

void ULoadingFXProtoSubsystem::RunLoaderCallbacksTest(bool bQuitWhenDone)
{
	static const TCHAR* const Tag = TEXT("[Callbacks]");

	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();
	IConsoleVariable* DelayFrames = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
	if (!IconSubsystem || !Loader || !DelayFrames)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s ULoadingFXIconSubsystem, ULoadingFXLoaderSubsystem or s.StreamableDelegateDelayFrames not found"), Tag);
		return;
	}
	if (IconSubsystem->IsIconVisible() || IconSubsystem->GetRequestCount() > 0)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s the loading icon is in use: release its requests first (LoadingFX.Icon.Hide all)"), Tag);
		return;
	}

	const auto StartChain = [this](const TArray<FSoftObjectPath>& Paths)
	{
		bLoadChainRunning = true;
		LoadChainCount = LoadChainFrameCount = LoadChainMaxPerFrame = 0;
		LoadInChain(Paths);
	};
	const auto EndChain = [this]()
	{
		bLoadChainRunning = false;
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks]   after 0.5 s: %d completion(s), at most %d in one frame (expect many, 1; 1000, the test's cap, before the fix: the frame never ended)"),
			LoadChainCount, LoadChainMaxPerFrame);
	};
	const TArray<FSoftObjectPath> InMemory = { LoadingFXProto::LoaderMaterial(TEXT("M_LoadingDotRing")) };
	const int32 SavedDelayFrames = DelayFrames->GetInt();

	SequenceSteps.Reset();

	// The loader finishes a load with nothing to load on the next tick of the core ticker, which also runs the tickers
	// added during its own tick.
	SequenceSteps.Add({ 0.5f, [StartChain]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks] 1/6 the OnCompleted of a load with no assets starts the next one"));
		StartChain({});
	} });
	SequenceSteps.Add({ 0.5f, EndChain });

	SequenceSteps.Add({ 0.5f, [StartChain, InMemory, DelayFrames]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks] 2/6 the same with an asset in memory and s.StreamableDelegateDelayFrames 0"));
		DelayFrames->Set(0, ECVF_SetByConsole);
		StartChain(InMemory);
	} });
	SequenceSteps.Add({ 0.5f, [EndChain, DelayFrames, SavedDelayFrames]()
	{
		EndChain();
		DelayFrames->Set(SavedDelayFrames, ECVF_SetByConsole);
	} });

	// The node returns the action before it activates it, so a Blueprint can cancel from the icon's show event.
	const auto RunAction = [this, IconSubsystem](const TCHAR* Material, bool bCancelOnShow, bool bCancelAfterwards)
	{
		LoaderCaseStartSeconds = FPlatformTime::Seconds();
		LoaderCompletedCount = LoaderCanceledCount = 0;
		CallbackTestAction = ULoadingFXLoadAssetsAsyncAction::LoadAssetsAsync(GetGameInstance(),
			{ TSoftObjectPtr<UObject>(LoadingFXProto::LoaderMaterial(Material)) }, {}, TEXT("LFXProto.CallbacksAction"), this, true);
		CallbackTestAction->OnCompleted.AddDynamic(this, &ThisClass::HandleLoaderActionCompleted);
		CallbackTestAction->OnCanceled.AddDynamic(this, &ThisClass::HandleLoaderActionCanceled);

		const LoadingFXProto::FScopedNoIconDelays NoDelays;
		int32 Shown = 0;
		const FDelegateHandle Canceler = IconSubsystem->OnVisibilityChangedNative.AddLambda([this, bCancelOnShow, &Shown](bool bVisible)
		{
			if (bVisible)
			{
				++Shown;
				if (bCancelOnShow)
				{
					CallbackTestAction->Cancel();
				}
			}
		});
		CallbackTestAction->Activate();
		IconSubsystem->OnVisibilityChangedNative.Remove(Canceler);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks]   after the node: icon shown %d time(s), icon requests=%d, completed=%d canceled=%d (expect 1, %d, 0 0: no event fires inside the node)"),
			Shown, IconSubsystem->GetRequestCount(), LoaderCompletedCount, LoaderCanceledCount, bCancelOnShow ? 0 : 1);

		if (bCancelAfterwards)
		{
			CallbackTestAction->Cancel();
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks]   after another Cancel: icon requests=%d"), IconSubsystem->GetRequestCount());
		}

		// Only the game instance keeps the action now. A GC before the next tick must not lose its On Canceled.
		CallbackTestAction = nullptr;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
	};
	const auto ReportAction = [this, Loader, IconSubsystem]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks]   0.5 s later: completed=%d canceled=%d, icon requests=%d (expect 0 1, 0). Active loads (expect none):"),
			LoaderCompletedCount, LoaderCanceledCount, IconSubsystem->GetRequestCount());
		Loader->DumpLoads();
		Loader->ReleaseAll();
	};

	SequenceSteps.Add({ 0.5f, [RunAction]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks] 3/6 Load Assets Async with the icon, Cancel from the icon's show event inside the node (no show delay)"));
		RunAction(TEXT("M_LoadingGooey"), /*bCancelOnShow*/ true, /*bCancelAfterwards*/ false);
	} });
	SequenceSteps.Add({ 0.5f, ReportAction });
	SequenceSteps.Add({ 0.5f, [RunAction]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks] 4/6 the same, with a second Cancel right after the node"));
		RunAction(TEXT("M_LoadingHoneycomb"), /*bCancelOnShow*/ true, /*bCancelAfterwards*/ true);
	} });
	SequenceSteps.Add({ 0.5f, ReportAction });

	SequenceSteps.Add({ 0.5f, [this, Loader]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks] 5/6 ReleaseAll with loads A and B in flight, A's OnCanceled releasing B"));
		StartLoadsReleasingEachOther(nullptr);
		Loader->ReleaseAll();
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks]   released: active A=%d B=%d (expect 0 0, and no warning about a load that is not active above)"),
			Loader->IsHandleActive(LoaderHandles[0]) ? 1 : 0, Loader->IsHandleActive(LoaderHandles[1]) ? 1 : 0);
	} });

	SequenceSteps.Add({ 0.5f, [this]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks] 6/6 the owner of loads A and B destroyed while they are in flight, A's OnCanceled releasing B"));
		AActor* Owner = GetWorld() ? GetWorld()->SpawnActor<AActor>() : nullptr;
		StartLoadsReleasingEachOther(Owner);
		if (Owner)
		{
			Owner->Destroy();
		}
	} });
	SequenceSteps.Add({ 0.5f, [this, Loader, IconSubsystem, bQuitWhenDone]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks]   0.5 s later: active A=%d B=%d (expect 0 0, and no warning about a load that is not active above)"),
			Loader->IsHandleActive(LoaderHandles[0]) ? 1 : 0, Loader->IsHandleActive(LoaderHandles[1]) ? 1 : 0);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Callbacks] finished: icon requests=%d (expect 0)"), IconSubsystem->GetRequestCount());
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("[Callbacks]"));
		}
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::RunEventOrderTest(bool bQuitWhenDone)
{
	static const TCHAR* const Tag = TEXT("[EventOrder]");

	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	if (!IconSubsystem)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s ULoadingFXIconSubsystem not found"), Tag);
		return;
	}
	if (IconSubsystem->IsIconVisible() || IconSubsystem->GetRequestCount() > 0)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("%s the loading icon is in use: release its requests first (LoadingFX.Icon.Hide all)"), Tag);
		return;
	}

	// Issue #34: a native listener that shows or hides the icon inside a visibility event. The recorders are bound
	// before it, so the native one runs after it (multicast delegates call the last bound first), and the Blueprint
	// delegate always runs after every native listener: before the fix both got the nested event first.
	const auto StartRecording = [this, IconSubsystem]()
	{
		EventOrderNative.Reset();
		EventOrderDynamic.Reset();
		IconSubsystem->OnVisibilityChanged.AddUniqueDynamic(this, &ULoadingFXProtoSubsystem::RecordDynamicVisibilityEvent);
		return IconSubsystem->OnVisibilityChangedNative.AddWeakLambda(this, [this](bool bVisible)
		{
			EventOrderNative += bVisible ? TEXT(" true") : TEXT(" false");
		});
	};
	const auto StopRecording = [this, IconSubsystem](FDelegateHandle NativeRecorder)
	{
		IconSubsystem->OnVisibilityChangedNative.Remove(NativeRecorder);
		IconSubsystem->OnVisibilityChanged.RemoveDynamic(this, &ULoadingFXProtoSubsystem::RecordDynamicVisibilityEvent);
	};

	SequenceSteps.Reset();

	SequenceSteps.Add({ 0.5f, [this, IconSubsystem, StartRecording, StopRecording]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder] 1/5 a native listener releases every request on the show event (the steps of issue #34)"));
		const LoadingFXProto::FScopedNoIconDelays NoDelays;
		const FDelegateHandle NativeRecorder = StartRecording();
		bool bReleased = false;
		const FDelegateHandle Releaser = IconSubsystem->OnVisibilityChangedNative.AddLambda([IconSubsystem, &bReleased](bool bVisible)
		{
			if (bVisible && !bReleased)
			{
				bReleased = true;
				IconSubsystem->ReleaseAll();
			}
		});

		IconSubsystem->Acquire(TEXT("LFXProto.EventOrder"));

		IconSubsystem->OnVisibilityChangedNative.Remove(Releaser);
		StopRecording(NativeRecorder);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder]   native recorder:%s, Blueprint delegate:%s, IsIconVisible=%d, requests=%d (expect true false, true false, 0, 0; both read false true before the fix)"),
			*EventOrderNative, *EventOrderDynamic, IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount());
	} });

	SequenceSteps.Add({ 0.5f, [this, IconSubsystem, StartRecording, StopRecording]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder] 2/5 a native listener acquires again on the hide event"));
		const LoadingFXProto::FScopedNoIconDelays NoDelays;
		FLoadingFXIconHandle FirstHandle = IconSubsystem->Acquire(TEXT("LFXProto.EventOrder First"));
		const FDelegateHandle NativeRecorder = StartRecording();
		bool bAcquiredAgain = false;
		const FDelegateHandle Reacquirer = IconSubsystem->OnVisibilityChangedNative.AddLambda([this, IconSubsystem, &bAcquiredAgain](bool bVisible)
		{
			if (!bVisible && !bAcquiredAgain)
			{
				bAcquiredAgain = true;
				EventOrderHandle = IconSubsystem->Acquire(TEXT("LFXProto.EventOrder Again"));
			}
		});

		IconSubsystem->Release(FirstHandle);

		IconSubsystem->OnVisibilityChangedNative.Remove(Reacquirer);
		StopRecording(NativeRecorder);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder]   native recorder:%s, Blueprint delegate:%s, IsIconVisible=%d, requests=%d (expect false true, false true, 1, 1; both read true false before the fix)"),
			*EventOrderNative, *EventOrderDynamic, IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount());

		IconSubsystem->Release(EventOrderHandle);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder]   after releasing that request: IsIconVisible=%d, requests=%d (expect 0, 0)"),
			IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount());
	} });

	SequenceSteps.Add({ 0.5f, [this, IconSubsystem, StartRecording, StopRecording]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder] 3/5 a Blueprint listener releases every request on the show event"));
		const LoadingFXProto::FScopedNoIconDelays NoDelays;
		const FDelegateHandle NativeRecorder = StartRecording();
		IconSubsystem->OnVisibilityChanged.AddUniqueDynamic(this, &ULoadingFXProtoSubsystem::ReleaseAllOnShowEvent);

		IconSubsystem->Acquire(TEXT("LFXProto.EventOrder"));

		IconSubsystem->OnVisibilityChanged.RemoveDynamic(this, &ULoadingFXProtoSubsystem::ReleaseAllOnShowEvent);
		StopRecording(NativeRecorder);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder]   native recorder:%s, Blueprint delegate:%s, IsIconVisible=%d, requests=%d (expect true false, true false, 0, 0)"),
			*EventOrderNative, *EventOrderDynamic, IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount());
	} });

	SequenceSteps.Add({ 0.5f, [this, IconSubsystem, StartRecording, StopRecording]()
	{
		// The follow-up on issue #34: with every event queued, each temporary request added a show and a hide, and the
		// queued hide came after the guard was gone, so the listener ran again on every one of them.
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder] 4/5 a native hide listener behind a scoped guard acquires and releases a temporary request"));
		const LoadingFXProto::FScopedNoIconDelays NoDelays;
		const FDelegateHandle NativeRecorder = StartRecording();
		bool bBusy = false;
		int32 Runs = 0;
		const FDelegateHandle Guarded = IconSubsystem->OnVisibilityChangedNative.AddLambda([IconSubsystem, &bBusy, &Runs](bool bVisible)
		{
			// The cap only keeps the test from hanging.
			if (bVisible || bBusy || Runs >= 10)
			{
				return;
			}
			TGuardValue<bool> Guard(bBusy, true);
			++Runs;
			FLoadingFXIconHandle Temporary = IconSubsystem->Acquire(TEXT("LFXProto.EventOrder Temporary"));
			IconSubsystem->Release(Temporary);
		});

		FLoadingFXIconHandle Original = IconSubsystem->Acquire(TEXT("LFXProto.EventOrder Original"));
		IconSubsystem->Release(Original);

		IconSubsystem->OnVisibilityChangedNative.Remove(Guarded);
		StopRecording(NativeRecorder);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder]   listener runs=%d, native recorder:%s, Blueprint delegate:%s, IsIconVisible=%d, requests=%d (expect 1, true false, true false, 0, 0; the runs reached the test's cap of 10 with the queue)"),
			Runs, *EventOrderNative, *EventOrderDynamic, IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount());
	} });

	SequenceSteps.Add({ 0.5f, [IconSubsystem]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder] 5/5 a native listener acquires on every hide event and releases on every show event (never settles)"));
		const LoadingFXProto::FScopedNoIconDelays NoDelays;
		int32 Runs = 0;
		const FDelegateHandle Toggler = IconSubsystem->OnVisibilityChangedNative.AddLambda([IconSubsystem, &Runs](bool bVisible)
		{
			// The cap only keeps the test from hanging; the plugin should stop well before it.
			if (Runs >= 1000)
			{
				return;
			}
			++Runs;
			if (bVisible)
			{
				IconSubsystem->ReleaseAll();
			}
			else
			{
				IconSubsystem->Acquire(TEXT("LFXProto.EventOrder Toggle"));
			}
		});

		const double StartSeconds = FPlatformTime::Seconds();
		IconSubsystem->Acquire(TEXT("LFXProto.EventOrder Toggle"));
		const double Milliseconds = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;

		IconSubsystem->OnVisibilityChangedNative.Remove(Toggler);
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder]   listener runs=%d in %.1f ms, IsIconVisible=%d, requests=%d (expect 100 with the plugin's warning just above, 1, 1: the last event, a hide, acquired again)"),
			Runs, Milliseconds, IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount());

		IconSubsystem->ReleaseAll();
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder]   after Release All: IsIconVisible=%d, requests=%d (expect 0, 0)"),
			IconSubsystem->IsIconVisible() ? 1 : 0, IconSubsystem->GetRequestCount());
	} });

	SequenceSteps.Add({ 0.5f, [bQuitWhenDone]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[EventOrder] finished"));
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("[EventOrder]"));
		}
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::RecordDynamicVisibilityEvent(bool bVisible)
{
	EventOrderDynamic += bVisible ? TEXT(" true") : TEXT(" false");
}

void ULoadingFXProtoSubsystem::ReleaseAllOnShowEvent(bool bVisible)
{
	if (bVisible)
	{
		if (ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>())
		{
			IconSubsystem->ReleaseAll();
		}
	}
}

void ULoadingFXProtoSubsystem::StartSectionCase(const FString& Description)
{
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Section] %s"), *Description);
	SectionCaseStartSeconds = FPlatformTime::Seconds();
	SectionCaseStartFrame = GFrameCounter;
}

void ULoadingFXProtoSubsystem::ReportSectionState(const TCHAR* Step, const FString& Expect) const
{
	const ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	const IGameMoviePlayer* MoviePlayer = GetMoviePlayer();
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Section]   %s at %.2fs (frame +%llu): in section=%d MoviePlayer playing=%d (expect %s)"),
		Step, FPlatformTime::Seconds() - SectionCaseStartSeconds, GFrameCounter - SectionCaseStartFrame,
		IconSubsystem && IconSubsystem->IsInBlockingSection() ? 1 : 0, MoviePlayer && MoviePlayer->IsMovieCurrentlyPlaying() ? 1 : 0, *Expect);
}

void ULoadingFXProtoSubsystem::RunInWorldTick(TFunction<void()> Action)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, MoveTemp(Action)));
	}
}

void ULoadingFXProtoSubsystem::RunOnPostedMousePress(TFunction<void()> Action)
{
#if PLATFORM_WINDOWS
	UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
	const TSharedPtr<SWindow> Window = ViewportClient ? ViewportClient->GetWindow() : nullptr;
	if (!Window.IsValid() || !Window->GetNativeWindow().IsValid())
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("[Section]   no game window to post a mouse press to"));
		return;
	}

	SectionMousePress = MakeShared<LoadingFXProto::FRunOnMousePress>(MoveTemp(Action));
	FSlateApplication::Get().RegisterInputPreProcessor(SectionMousePress);

	// Through the queue the engine loop pumps, as a real click comes, without moving the cursor.
	const HWND WindowHandle = static_cast<HWND>(Window->GetNativeWindow()->GetOSWindowHandle());
	::PostMessageW(WindowHandle, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
	::PostMessageW(WindowHandle, WM_LBUTTONUP, 0, MAKELPARAM(10, 10));
#else
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Section]   skipped: posts a Windows message"));
#endif
}

void ULoadingFXProtoSubsystem::RunInWidgetTick(TFunction<void()> Action)
{
	UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
	if (!ViewportClient)
	{
		return;
	}

	HideSectionTickWidget();
	SectionTickWidget = SNew(LoadingFXProto::SRunInTick, MoveTemp(Action)).Visibility(EVisibility::HitTestInvisible);
	ViewportClient->AddViewportWidgetContent(SectionTickWidget.ToSharedRef(), LoadingFXProto::ViewportOverlayZOrder + 2);
}

void ULoadingFXProtoSubsystem::HideSectionTickWidget()
{
	if (SectionTickWidget.IsValid())
	{
		if (UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient())
		{
			ViewportClient->RemoveViewportWidgetContent(SectionTickWidget.ToSharedRef());
		}
	}
	SectionTickWidget.Reset();
}

void ULoadingFXProtoSubsystem::CallIconFunction(const TCHAR* Command)
{
	ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
	if (!IconSubsystem || !IconSubsystem->CallFunctionByNameWithArguments(Command, *GLog, nullptr, /*bForceCallWithNonExec*/ true))
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("[Section]   calling '%s' through its UFunction failed"), Command);
	}
}

void ULoadingFXProtoSubsystem::ShowSectionButton()
{
	UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
	if (!ViewportClient || SectionButtonRoot.IsValid())
	{
		return;
	}

	SectionButtonClicks = 0;
	SectionButton = SNew(SButton)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.OnClicked_Lambda([this]()
		{
			++SectionButtonClicks;
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Section]   in OnClicked: focus on %s (expect SButton (the button))"), *LoadingFXProto::DescribeFocus(SectionButton));
			CallIconFunction(TEXT("BeginBlockingSection LFXProto.Section7"));
			ReportSectionState(TEXT("in OnClicked, after Begin"), TEXT("in section=1 MoviePlayer playing=1"));
			SimulateBlockingWork(1.0f, false);
			CallIconFunction(TEXT("EndBlockingSection"));
			ReportSectionState(TEXT("in OnClicked, after End"), TEXT("in section=0 MoviePlayer playing=0"));
			UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient();
			const TSharedPtr<SWindow> Window = ViewportClient ? ViewportClient->GetWindow() : nullptr;
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Section]   in OnClicked, after End: focus on %s, the button is in the game window=%d (expect SButton (the button), 1)"),
				*LoadingFXProto::DescribeFocus(SectionButton),
				Window.IsValid() && SectionButton.IsValid() && LoadingFXProto::CountWidgetsOfType(Window.ToSharedRef(), SectionButton->GetType()) > 0 ? 1 : 0);
			return FReply::Handled();
		})
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("Blocking section (1 s)")))
		];

	SectionButtonRoot = SNew(SBox)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(240.0f)
			.HeightOverride(60.0f)
			[
				SectionButton.ToSharedRef()
			]
		];
	ViewportClient->AddViewportWidgetContent(SectionButtonRoot.ToSharedRef(), LoadingFXProto::ViewportOverlayZOrder + 2);
}

void ULoadingFXProtoSubsystem::ClickSectionButton()
{
	if (!SectionButton.IsValid() || !FSlateApplication::IsInitialized())
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("[Section]   no button to click"));
		return;
	}

	// As a menu that is driven by keyboard or gamepad has it: the focus on the button that starts the work.
	FSlateApplication::Get().SetAllUserFocus(SectionButton, EFocusCause::SetDirectly);

	FVector2D Center;
	const bool bHandled = LoadingFXProto::SynthesizeClick(*SectionButton, Center);
	UE_LOG(LogLoadingFXProto, Display, TEXT("[Section]   synthesized a click at (%.0f, %.0f): handled=%d"), Center.X, Center.Y, bHandled ? 1 : 0);
}

void ULoadingFXProtoSubsystem::RunClickButton(const FString& ButtonNames, float ShotDelay, bool bQuitWhenDone)
{
	SequenceSteps.Reset();

	TArray<FString> Names;
	ButtonNames.ParseIntoArray(Names, TEXT("+"));
	for (const FString& ButtonName : Names)
	{
		// A second for the level's widgets to be created and laid out (the click needs their geometry).
		SequenceSteps.Add({ 1.0f, [this, ButtonName]()
		{
			UButton* Button = nullptr;
			for (TObjectIterator<UButton> It; It; ++It)
			{
				if (It->GetName() == ButtonName && It->GetCachedWidget().IsValid() && It->GetWorld() == GetWorld())
				{
					Button = *It;
					break;
				}
			}
			if (!Button)
			{
				UE_LOG(LogLoadingFXProto, Warning, TEXT("[Click] no button named %s on screen"), *ButtonName);
				return;
			}

			const double StartSeconds = FPlatformTime::Seconds();
			FVector2D Position;
			const bool bHandled = LoadingFXProto::SynthesizeClick(*Button->GetCachedWidget(), Position);
			UE_LOG(LogLoadingFXProto, Display, TEXT("[Click] clicked %s (%s) at (%.0f, %.0f): handled=%d, the click took %.2fs"),
				*ButtonName, *Button->GetPathName(), Position.X, Position.Y, bHandled ? 1 : 0, FPlatformTime::Seconds() - StartSeconds);
		} });
	}

	SequenceSteps.Add({ ShotDelay, []()
	{
		LoadingFXProto::RequestScreenshot(TEXT("Click"), TEXT("LFXProto_Click.png"));
	} });

	SequenceSteps.Add({ 1.5f, [bQuitWhenDone]()
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Click] finished"));
		if (bQuitWhenDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("[Click]"));
		}
	} });

	StartSequence();
}

void ULoadingFXProtoSubsystem::HideSectionButton()
{
	if (SectionButtonRoot.IsValid())
	{
		if (UGameViewportClient* ViewportClient = GetGameInstance()->GetGameViewportClient())
		{
			ViewportClient->RemoveViewportWidgetContent(SectionButtonRoot.ToSharedRef());
		}
	}
	SectionButtonRoot.Reset();
	SectionButton.Reset();
}

void ULoadingFXProtoSubsystem::HandleIconVisibilityChanged(bool bVisible)
{
	IconTestEvents.Emplace(bVisible, FPlatformTime::Seconds());
}

void ULoadingFXProtoSubsystem::HandleSyncLoadPackage(const FString& PackageName)
{
	if (PackageName == IconPackageName)
	{
		++IconPackageSyncLoads;
		UE_LOG(LogLoadingFXProto, Display, TEXT("[Preload] sync load of the icon material package %s (#%d)"), *PackageName, IconPackageSyncLoads);
	}
}

void ULoadingFXProtoSubsystem::SimulateBlockingWork(float Seconds, bool bCollectGarbage) const
{
	// Stands in for a synchronous load: the game thread does not return to the engine loop until it is done.
	const double StartSeconds = FPlatformTime::Seconds();
	bool bCollected = false;
	while (FPlatformTime::Seconds() - StartSeconds < Seconds)
	{
		FPlatformProcess::Sleep(0.01f);

		if (bCollectGarbage && !bCollected && FPlatformTime::Seconds() - StartSeconds >= Seconds * 0.5)
		{
			const double GCStartSeconds = FPlatformTime::Seconds();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			bCollected = true;
			UE_LOG(LogLoadingFXProto, Display, TEXT("GC during block took %.1f ms"), (FPlatformTime::Seconds() - GCStartSeconds) * 1000.0);
		}
	}
}

void ULoadingFXProtoSubsystem::OpenLevel(const FString& MapName)
{
	UGameplayStatics::OpenLevel(GetGameInstance(), FName(*MapName));
}

void ULoadingFXProtoSubsystem::LogOverlayStats(const TCHAR* Context, double ElapsedSeconds) const
{
	if (!LoadingScreenOverlay.IsValid())
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("[%s] done in %.2fs: no loading screen was shown"), Context, ElapsedSeconds);
		return;
	}

	UE_LOG(LogLoadingFXProto, Display, TEXT("[%s] done in %.2fs: loading screen '%s' painted %d times, %d of them off the game thread"),
		Context, ElapsedSeconds, *LoadingScreenOverlay->GetLabel(),
		LoadingScreenOverlay->GetPaintCount(), LoadingScreenOverlay->GetOffGameThreadPaintCount());
}

void ULoadingFXProtoSubsystem::StartIconFrameProbe(double SaveFrameAtSeconds)
{
	StopIconFrameProbe();
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	// The lambda holds its own reference: the render thread may still be in it when the probe stops.
	IconFrameProbe = MakeShared<FLoadingFXProtoIconFrameProbe, ESPMode::ThreadSafe>();
	IconFrameProbe->SaveFrameAtSeconds = SaveFrameAtSeconds;
	FSlateRenderer::FOnBackBufferReadyToPresent& BackBufferReady = FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent();
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
	BackBufferReadyHandle = BackBufferReady.AddLambda([Probe = IconFrameProbe](SWindow&, ISlateViewportProvider& Viewport)
	{
		Probe->Sample(Viewport.GetBackBufferResource());
	});
#else
	BackBufferReadyHandle = BackBufferReady.AddLambda([Probe = IconFrameProbe](SWindow&, const FTextureRHIRef& BackBuffer)
	{
		Probe->Sample(BackBuffer.GetReference());
	});
#endif
}

void ULoadingFXProtoSubsystem::StopIconFrameProbe()
{
	if (BackBufferReadyHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(BackBufferReadyHandle);
	}
	BackBufferReadyHandle.Reset();
}

void ULoadingFXProtoSubsystem::ReportIconFrameProbe() const
{
	if (!IconFrameProbe.IsValid())
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("[IconTravel] no frame probe (Slate is not initialized)"));
		return;
	}

	// Phases: on the loading screen before the show delay ended, on the loading screen after it, in the viewport
	// after the load. Game frames show the start map until MoviePlayer started, and the render thread presents the
	// last of them a little later, so the first 0.1 s of MoviePlayer is left out too.
	const double FirstFrameSeconds = IconTravelMovieStartSeconds + 0.1;
	const double ShowAtSeconds = IconTravelAcquireSeconds + GetDefault<ULoadingFXSettings>()->IconShowDelay;
	const FColor ExpectedBackground = GetDefault<ULoadingFXSettings>()->LoadingScreenBackgroundColor.ToFColor(true);
	int32 Frames[3] = {};
	int32 IconFrames[3] = {};
	int32 BackgroundFrames = 0;
	double FirstIconOnLoadingScreen = -1.0;
	int32 LoadingScreenFrames = 0;
	FColor FirstBackground;
	FColor LastBackground;
	{
		FScopeLock ScopeLock(&IconFrameProbe->Lock);
		for (const FLoadingFXProtoIconFrameProbe::FFrame& Frame : IconFrameProbe->Frames)
		{
			if (Frame.Seconds < FirstFrameSeconds)
			{
				continue;
			}
			const int32 Phase = Frame.Seconds < ShowAtSeconds ? 0 : (Frame.Seconds < IconTravelLoadEndSeconds ? 1 : 2);
			const bool bIcon = Frame.IconPixels >= FLoadingFXProtoIconFrameProbe::MinIconPixels;
			++Frames[Phase];
			IconFrames[Phase] += bIcon ? 1 : 0;
			if (Phase == 1 && bIcon && FirstIconOnLoadingScreen < 0.0)
			{
				FirstIconOnLoadingScreen = Frame.Seconds - ShowAtSeconds;
			}
			if (Phase < 2)
			{
				// Within a few steps of the sRGB value: Slate's gamma curve is not exactly the sRGB one.
				const FColor& Pixel = Frame.Background;
				const bool bBackground = FMath::Max3(FMath::Abs(Pixel.R - ExpectedBackground.R), FMath::Abs(Pixel.G - ExpectedBackground.G), FMath::Abs(Pixel.B - ExpectedBackground.B)) <= 4;
				BackgroundFrames += bBackground ? 1 : 0;
				FirstBackground = LoadingScreenFrames++ == 0 ? Pixel : FirstBackground;
				LastBackground = Pixel;
			}
		}
	}

	UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] frames showing the icon (back buffer readback): loading screen within the show delay %d of %d (expect 0), loading screen after it %d of %d (expect all but a frame or two: the first came %.3fs after the delay ended), viewport after the load %d of %d (expect all)"),
		IconFrames[0], Frames[0], IconFrames[1], Frames[1], FirstIconOnLoadingScreen, IconFrames[2], Frames[2]);
	UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] loading screen frames with the background %s: %d of %d (expect all); first %s, last %s"),
		*ExpectedBackground.ToString(), BackgroundFrames, LoadingScreenFrames, *FirstBackground.ToString(), *LastBackground.ToString());
	if (BackgroundFrames < LoadingScreenFrames)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("[IconTravel] the loading screen background does not match LoadingScreenBackgroundColor"));
	}
	if (Frames[1] == 0)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("[IconTravel] no loading screen frame after the show delay: the simulated load must last longer than IconShowDelay"));
	}
	else if (IconFrames[1] * 10 < Frames[1] * 9)
	{
		UE_LOG(LogLoadingFXProto, Warning, TEXT("[IconTravel] the icon is missing from the loading screen (issue #5)"));
	}
}

void ULoadingFXProtoSubsystem::HandlePrepareLoadingScreen()
{
	// Called by PlayMovie() (e.g. MoviePlayer's own PreLoadMap hook) when nobody set up a loading screen.
	// v1 behavior under test: take over only when our icon is showing, or when a travel test asked for it.
	if (!bTravelPending && !ViewportOverlay.IsValid())
	{
		return;
	}

	LoadingScreenOverlay = MakeOverlay(bTravelPending
		? FString::Printf(TEXT("Travel +%.1fs"), TravelExtraLoadSeconds)
		: FString(TEXT("LoadMap (overlay was visible)")));

	FLoadingScreenAttributes Attributes;
	Attributes.WidgetLoadingScreen = LoadingScreenOverlay;
	Attributes.bAutoCompleteWhenLoadingCompletes = true;
	GetMoviePlayer()->SetupLoadingScreen(Attributes);
	UE_LOG(LogLoadingFXProto, Display, TEXT("Loading screen prepared for LoadMap: %s"), *LoadingScreenOverlay->GetLabel());
}

void ULoadingFXProtoSubsystem::HandleMoviePlaybackStarted()
{
	// Runs inside PlayMovie(), i.e. inside LoadMap for travel: sleeping here lengthens the blocked section.
	if (bIconTravelPending)
	{
		IconTravelMovieStartSeconds = FPlatformTime::Seconds();
	}
	if ((bTravelPending || bIconTravelPending) && TravelExtraLoadSeconds > 0.0f)
	{
		UE_LOG(LogLoadingFXProto, Display, TEXT("Simulating +%.1fs of map loading%s"), TravelExtraLoadSeconds,
			bIconTravelPending ? TEXT(" (MoviePlayer started, so a loading screen was prepared: see LogLoadingFX)") : TEXT(""));
		SimulateBlockingWork(TravelExtraLoadSeconds, false);
	}
}

void ULoadingFXProtoSubsystem::HandlePostLoadMap(UWorld* LoadedWorld)
{
	if (TravelStartSeconds <= 0.0)
	{
		return;
	}

	const FString MapName = LoadedWorld ? LoadedWorld->GetPackage()->GetName() : FString(TEXT("<none>"));
	if (bIconTravelPending)
	{
		IconTravelLoadEndSeconds = FPlatformTime::Seconds();
		UE_LOG(LogLoadingFXProto, Display, TEXT("[IconTravel] LoadMap %s done in %.2fs"), *MapName, FPlatformTime::Seconds() - TravelStartSeconds);
	}
	else
	{
		LogOverlayStats(*FString::Printf(TEXT("LoadMap %s"), *MapName), FPlatformTime::Seconds() - TravelStartSeconds);
	}

	if (bReleaseIconTestInLoadMap)
	{
		// Still inside LoadMap: the core ticker has not run since the load started.
		bReleaseIconTestInLoadMap = false;
		if (ULoadingFXIconSubsystem* IconSubsystem = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>())
		{
			IconSubsystem->Release(IconTestHandle);
			ReportIconCase(TEXT("[ShowDelay]"), TEXT("released in PostLoadMapWithWorld"), IconTestReleaseInLoadMapExpect);
		}
	}

	bTravelPending = false;
	bIconTravelPending = false;
	TravelStartSeconds = 0.0;
}

bool ULoadingFXProtoSubsystem::TickSequence(float DeltaTime)
{
	if (NextSequenceStep >= SequenceSteps.Num())
	{
		SequenceTickerHandle.Reset();
		return false;
	}

	if (FPlatformTime::Seconds() < NextSequenceStepTime)
	{
		return true;
	}

	// Copy the action: it may block or travel, and RunAll() may rebuild the array.
	const TFunction<void()> Action = SequenceSteps[NextSequenceStep].Action;
	++NextSequenceStep;
	Action();

	if (NextSequenceStep < SequenceSteps.Num())
	{
		NextSequenceStepTime = FPlatformTime::Seconds() + SequenceSteps[NextSequenceStep].DelayBefore;
	}
	return true;
}
