// Copyright 2026 Silvan Teufel / Teufel-Engineering.com All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CineCameraActor.h"
#include "GameFramework/Actor.h"
#include "Engine/EngineTypes.h"
#include "Engine/StaticMesh.h"
#include "EasyShotCineCameraActor.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogEasyShot, Log, All);

class UTextureRenderTarget2D;
class USceneCaptureComponent2D;
struct FImage;

USTRUCT(BlueprintType)
struct FEasyShotTargetEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "The class of the actor to spawn for the screenshot."))
	TSubclassOf<AActor> ActorClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "The static mesh to spawn if no ActorClass is specified."))
	UStaticMesh* Mesh;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "Relative location offset for this specific target."))
	FVector LocationOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "Relative rotation offset for this specific target."))
	FRotator RotationOffset = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "Extra distance multiplier for top/bottom shots of this target."))
	float TopBottomExtraMultiplier = 0.0f;
};

/** How the transparent matte (alpha) for an icon is produced. */
UENUM(BlueprintType)
enum class EEasyShotIconMatte : uint8
{
	/** Use the true coverage alpha from the scene capture (pixel-perfect, no tuning). Best for opaque/masked figures. */
	TrueAlpha  UMETA(DisplayName = "True Alpha (Scene Capture)"),
	/** Port of the Python icon_gen color-key: sample the corners, key out the background, fill holes, erode. Fallback for tricky materials. */
	ColorKey   UMETA(DisplayName = "Color Key (Python-style)")
};

/** Downscale filter used to resolve the supersampled capture to the final icon size. */
UENUM(BlueprintType)
enum class EEasyShotIconResizeFilter : uint8
{
	Lanczos4       UMETA(DisplayName = "Lanczos (Sharp)"),
	CubicMitchell  UMETA(DisplayName = "Cubic Mitchell (Balanced)"),
	AdaptiveSharp  UMETA(DisplayName = "Adaptive Sharp"),
	AdaptiveSmooth UMETA(DisplayName = "Adaptive Smooth")
};

UCLASS()
class EASYSHOT_API AEasyShotCineCameraActor : public ACineCameraActor
{
	GENERATED_BODY()

public:
	AEasyShotCineCameraActor(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void BeginPlay() override;

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "List of targets to take screenshots of."))
	TArray<FEasyShotTargetEntry> Targets;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "Global location offset applied to all spawned targets."))
	FVector GlobalLocationOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "Global rotation offset applied to all spawned targets."))
	FRotator GlobalRotationOffset = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "The width of the screenshot in pixels."))
	int32 ScreenshotWidth = 3840;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "The height of the screenshot in pixels."))
	int32 ScreenshotHeight = 2160;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "If true, takes screenshots from all 6 sides (Front, Right, Back, Left, Top, Bottom)."))
	bool bTakeScreenshotsFromAllSides = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "The percentage of the screen the target should fill (0.1 to 1.0).", ClampMin = "0.1", ClampMax = "1.0"))
	float FillPercentage = 0.9f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "Multiplier for the calculated camera distance."))
	float CameraDistanceMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "Additional world-space offset for the camera position."))
	FVector CameraWorldOffset = FVector(0.f, 0.f, 0.f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "Minimum distance the camera can be from the target."))
	float MinCameraDistance = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot", meta = (ToolTip = "Maximum distance the camera can be from the target."))
	float MaxCameraDistance = 5000.0f;

	// =====================================================================================
	//  ICON GENERATOR  (in-engine replacement for the Python icon_gen post-processor)
	//  Renders each target with a true transparent background and saves cropped, centred,
	//  padded, square PNG icons with alpha. Trigger it from the Details panel button below.
	// =====================================================================================

	/** Render transparent icon PNGs for every target and save them to the output folder. Runs in-editor and at runtime. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "EasyShot|Icons", meta = (ToolTip = "Render transparent icon PNGs for every target (all sizes, all sides) into the output folder."))
	void GenerateIcons();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ToolTip = "How the transparent alpha is produced. True Alpha is best for normal figures; Color Key ports the Python approach for tricky materials."))
	EEasyShotIconMatte IconMatteSource = EEasyShotIconMatte::TrueAlpha;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (EditCondition = "IconMatteSource == EEasyShotIconMatte::TrueAlpha", ToolTip = "If the true-alpha matte comes out empty/opaque (e.g. an unusual material), automatically retry that pose with the Color Key path."))
	bool bIconAutoFallbackToColorKey = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ToolTip = "Square icon sizes (px) to export from a single capture. Empty falls back to 256."))
	TArray<int32> IconSizes = { 128, 256, 512 };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ClampMin = "1", ClampMax = "8", ToolTip = "Render at IconSize*factor then downscale, for anti-aliased edges. 4 is a good default."))
	int32 IconSupersampleFactor = 4;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ToolTip = "Output folder for icons. Leave empty to use <Project>/Saved/Icons."))
	FDirectoryPath IconOutputDir;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ClampMin = "0.0", ClampMax = "0.45", ToolTip = "Transparent padding around the figure, as a fraction of its longer side."))
	float IconPadFraction = 0.06f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ClampMin = "0.0", ClampMax = "4.0", ToolTip = "Linear brightness multiplier applied to the icon."))
	float IconBrightness = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ClampMin = "0.0", ClampMax = "1.0", ToolTip = "Grayscale->tint colorize amount (0 = original colors, 1 = fully tinted). Uses Icon Tint as the highlight color."))
	float IconColorizeAmount = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (EditCondition = "IconColorizeAmount > 0.0", ToolTip = "Tint/colorize highlight color (white maps to this)."))
	FLinearColor IconTint = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ClampMin = "0", ClampMax = "254", ToolTip = "Alpha (0-255) below which a pixel counts as empty when cropping to the figure."))
	int32 IconAlphaThreshold = 8;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ToolTip = "Downscale filter used to resolve the supersampled capture to each icon size."))
	EEasyShotIconResizeFilter IconResizeFilter = EEasyShotIconResizeFilter::Lanczos4;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ToolTip = "Override the scene exposure for the icon capture. Enable if icons come out too dark or too bright."))
	bool bIconOverrideExposure = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (EditCondition = "bIconOverrideExposure", ClampMin = "-8.0", ClampMax = "8.0", ToolTip = "Exposure compensation (EV) applied to the icon capture. Higher = brighter."))
	float IconExposureBias = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (ToolTip = "Apply a smoothstep to the alpha for a harder-edged cutout (controlled substitute for erosion)."))
	bool bIconApplyAlphaContrast = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (EditCondition = "bIconApplyAlphaContrast", ClampMin = "0.0", ClampMax = "1.0", ToolTip = "Alpha below this becomes fully transparent."))
	float IconAlphaContrastLow = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons", meta = (EditCondition = "bIconApplyAlphaContrast", ClampMin = "0.0", ClampMax = "1.0", ToolTip = "Alpha above this becomes fully opaque."))
	float IconAlphaContrastHigh = 0.65f;

	// --- Color Key controls (ported from icon_gen_2.py; used when Icon Matte Source is Color Key, or as the auto fallback) ---

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons|Color Key", meta = (ClampMin = "0", ClampMax = "255", ToolTip = "Color difference (0-255, sRGB) below which a pixel is treated as background."))
	int32 IconColorKeyTolerance = 70;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons|Color Key", meta = (ClampMin = "0", ClampMax = "5", ToolTip = "Edge/halo erosion passes (3x3 min filter)."))
	int32 IconColorKeyErosion = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EasyShot|Icons|Color Key", meta = (ToolTip = "Flood-fill enclosed background regions back into the figure (stops holes)."))
	bool bIconColorKeyFillHoles = true;

private:
	// --- existing HighResShot pipeline ---
	void ProcessNext();
	void SpawnCurrentTarget();
	void CaptureScreenshot();
	void HandlePostScreenshot();
	void CleanupCurrentTarget();

	/** Shared framing: rotate for the side, measure camera-space bounds, place the actor to fill the frame, aim focus. */
	void FrameSpawnedActor(int32 SideIndex, float AspectRatio);

	// --- icon pipeline ---
	bool SetupIconRig(int32 CaptureResolution);
	void TeardownIconRig();
	void ApplyIconCaptureSettings();
	void PopulateIconShowOnlyList();
	bool CaptureAndBuildIconMatte(FImage& OutSquareLinear);
	void ColorGradeIcon(FImage& InOutLinear) const;
	bool SaveIconImages(const FImage& SquareLinear, const FString& BaseName);
	FString MakeIconBaseName(const FEasyShotTargetEntry& Entry, int32 TargetIndex, int32 SideIndex) const;
	void BuildColorKeyMask(const TArray64<FLinearColor>& Pixels, int32 Width, int32 Height, TArray<uint8>& OutMask) const;

	int32 CurrentTargetIndex = 0;
	int32 CurrentSideIndex = 0;

	UPROPERTY()
	AActor* CurrentSpawnedActor = nullptr;

	// Viewport-accurate color (SCS_FinalColorLDR, 8-bit sRGB).
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> IconColorRT = nullptr;

	// Clean coverage matte (SCS_SceneColorHDR, RGBA16f linear).
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> IconAlphaRT = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<USceneCaptureComponent2D> IconSceneCapture = nullptr;

	FTimerHandle StepTimerHandle;
};
