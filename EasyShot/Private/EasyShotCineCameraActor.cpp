// Copyright 2026 Silvan Teufel / Teufel-Engineering.com All Rights Reserved.

#include "EasyShotCineCameraActor.h"
#include "CineCameraComponent.h"

DEFINE_LOG_CATEGORY(LogEasyShot);
#include "Engine/World.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet/KismetMathLibrary.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/ArrowComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/PlayerController.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"
#include "Components/SceneComponent.h"

// --- Icon generator ---
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Scene.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "UnrealClient.h"
#include "RHIDefinitions.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Camera/CameraTypes.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"

namespace
{
	/** Mesh parts that are UI or gameplay helpers, not the model itself (selection ring, health bar, range circle...). */
	bool IsIconHelperComponent(const UActorComponent* Comp)
	{
		static const TCHAR* Tokens[] = {
			TEXT("select"), TEXT("icon"), TEXT("indicator"), TEXT("health"), TEXT("decal"), TEXT("range"),
			TEXT("circle"), TEXT("shadow"), TEXT("blob"), TEXT("widget"), TEXT("fow"), TEXT("fog"),
			TEXT("minimap"), TEXT("trigger"), TEXT("collision"), TEXT("capsule"), TEXT("arrow"), TEXT("billboard") };
		const FString Name = Comp->GetName().ToLower();
		for (const TCHAR* Token : Tokens)
		{
			if (Name.Contains(Token))
			{
				return true;
			}
		}
		return false;
	}

	FImageCore::EResizeImageFilter MapIconResizeFilter(EEasyShotIconResizeFilter Filter)
	{
		switch (Filter)
		{
		case EEasyShotIconResizeFilter::CubicMitchell:  return FImageCore::EResizeImageFilter::CubicMitchell;
		case EEasyShotIconResizeFilter::AdaptiveSharp:  return FImageCore::EResizeImageFilter::AdaptiveSharp;
		case EEasyShotIconResizeFilter::AdaptiveSmooth: return FImageCore::EResizeImageFilter::AdaptiveSmooth;
		case EEasyShotIconResizeFilter::Lanczos4:
		default:                                        return FImageCore::EResizeImageFilter::Lanczos4;
		}
	}
}

AEasyShotCineCameraActor::AEasyShotCineCameraActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = false;

	if (UCineCameraComponent* CameraComp = GetCineCameraComponent())
	{
		CameraComp->FocusSettings.FocusMethod = ECameraFocusMethod::Tracking;
	}
}

void AEasyShotCineCameraActor::BeginPlay()
{
	Super::BeginPlay();

	CurrentTargetIndex = 0;
	CurrentSideIndex = 0;

	// Ensure this camera is the view target for screenshot consistency
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC)
	{
		PC->SetViewTarget(this);
	}

	// Start the process with a small delay to ensure the world is ready
	GetWorldTimerManager().SetTimer(StepTimerHandle, this, &AEasyShotCineCameraActor::ProcessNext, 1.0f, false);
}

void AEasyShotCineCameraActor::ProcessNext()
{
	if (CurrentTargetIndex >= Targets.Num())
	{
		UE_LOG(LogEasyShot, Log, TEXT("EasyShot: All targets processed."));
		return;
	}

	if (CurrentSideIndex == 0)
	{
		SpawnCurrentTarget();
	}

	if (CurrentSpawnedActor)
	{
		// Ensure this camera is the view target
		APlayerController* PC = GetWorld()->GetFirstPlayerController();
		if (PC)
		{
			PC->SetViewTarget(this);
		}

		// Frame the actor for the current side using the screenshot aspect ratio.
		FrameSpawnedActor(CurrentSideIndex, (float)ScreenshotWidth / (float)ScreenshotHeight);

		// Small delay to let rendering catch up
		GetWorldTimerManager().SetTimer(StepTimerHandle, this, &AEasyShotCineCameraActor::CaptureScreenshot, 1.0f, false);
	}
	else
	{
		CurrentTargetIndex++;
		CurrentSideIndex = 0;
		ProcessNext();
	}
}

void AEasyShotCineCameraActor::FrameSpawnedActor(int32 SideIndex, float AspectRatio)
{
	if (!CurrentSpawnedActor || !Targets.IsValidIndex(CurrentTargetIndex))
	{
		return;
	}

	const FEasyShotTargetEntry& Entry = Targets[CurrentTargetIndex];

	// Initial rotation to identify "Front" face (+X)
	// Rotation: Face the camera base direction
	FVector CameraLocation = GetActorLocation();
	FRotator CameraRotation = GetActorRotation();
	FVector CameraForward = CameraRotation.Vector();

	FRotator FaceCameraRot = (-CameraForward).ToOrientationRotator();

	// Determine side rotation (6 sides when enabled):
	// 0: Front, 1: Right, 2: Back, 3: Left, 4: Top, 5: Bottom
	FRotator SideRotation = FRotator::ZeroRotator;
	if (bTakeScreenshotsFromAllSides)
	{
		switch (SideIndex)
		{
		case 0: SideRotation = FRotator(0.f,   0.f,   0.f); break;   // Front
		case 1: SideRotation = FRotator(0.f,  90.f,   0.f); break;   // Right
		case 2: SideRotation = FRotator(0.f, 180.f,   0.f); break;   // Back
		case 3: SideRotation = FRotator(0.f, 270.f,   0.f); break;   // Left
		case 4: SideRotation = FRotator(-90.f, 0.f,   0.f); break;   // Top (pitch up so top faces camera)
		case 5: SideRotation = FRotator( 90.f, 0.f,   0.f); break;   // Bottom (pitch down so bottom faces camera)
		default: SideRotation = FRotator::ZeroRotator; break;
		}
	}

	FRotator CurrentRotation = FaceCameraRot + Entry.RotationOffset + GlobalRotationOffset + SideRotation;
	CurrentSpawnedActor->SetActorRotation(CurrentRotation);
	CurrentSpawnedActor->UpdateComponentTransforms();

	// Calculate bounds in Camera Space for reliable framing
	FTransform WorldToCamera = GetActorTransform().Inverse();
	FBox CameraSpaceBox(ForceInit);
	bool bFoundAny = false;

	TArray<UPrimitiveComponent*> AllComps;
	CurrentSpawnedActor->GetComponents<UPrimitiveComponent>(AllComps, true);

	for (UPrimitiveComponent* Comp : AllComps)
	{
		if (Comp && Comp->IsVisible() && Comp->Bounds.SphereRadius > 1.0f)
		{
			FBox LocalBox(ForceInit);
			if (USkeletalMeshComponent* Skel = Cast<USkeletalMeshComponent>(Comp))
			{
				if (Skel->GetSkeletalMeshAsset())
				{
					LocalBox = Skel->GetSkeletalMeshAsset()->GetImportedBounds().GetBox();
				}
			}
			else if (UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Comp))
			{
				if (Static->GetStaticMesh())
				{
					LocalBox = Static->GetStaticMesh()->GetBounds().GetBox();
				}
			}

			if (!LocalBox.IsValid)
			{
				LocalBox = Comp->CalcBounds(FTransform::Identity).GetBox();
			}

			if (LocalBox.IsValid)
			{
				FTransform CompToCamera = Comp->GetComponentTransform() * WorldToCamera;
				FVector Corners[8];
				LocalBox.GetVertices(Corners);
				for (int32 i = 0; i < 8; ++i)
				{
					CameraSpaceBox += CompToCamera.TransformPosition(Corners[i]);
				}
				bFoundAny = true;
			}
		}
	}

	FVector BoxCenter;
	FVector BoxSize;

	if (bFoundAny)
	{
		BoxCenter = CameraSpaceBox.GetCenter();
		BoxSize = CameraSpaceBox.GetSize();
	}
	else
	{
		// Absolute Fallback
		FVector Origin, Extent;
		CurrentSpawnedActor->GetActorBounds(false, Origin, Extent);
		BoxCenter = WorldToCamera.TransformPosition(Origin);
		BoxSize = Extent * 2.0f;
	}

	// Robustness check: Ensure BoxSize is not zero
	if (BoxSize.IsNearlyZero())
	{
		BoxSize = FVector(200.0f, 200.0f, 200.0f);
	}

	UCineCameraComponent* CameraComp = GetCineCameraComponent();
	CameraComp->AspectRatio = AspectRatio;
	CameraComp->bConstrainAspectRatio = true;

	float HFOV = CameraComp->GetHorizontalFieldOfView();
	float VFOV = CameraComp->GetVerticalFieldOfView();
	if (HFOV <= 0.1f) HFOV = 90.0f;
	if (VFOV <= 0.1f) VFOV = 60.0f;

	float HFOVRad = FMath::DegreesToRadians(HFOV);
	float VFOVRad = FMath::DegreesToRadians(VFOV);

	// Distance needed to fit the box size in camera space
	float DistY = (BoxSize.Y * 0.5f) / (FillPercentage * FMath::Tan(HFOVRad * 0.5f));
	float DistZ = (BoxSize.Z * 0.5f) / (FillPercentage * FMath::Tan(VFOVRad * 0.5f));

	float DistanceToCenter = FMath::Max(DistY, DistZ) * CameraDistanceMultiplier;

	// If taking top/bottom shots, push the actor further away if multiplier is set
	if (bTakeScreenshotsFromAllSides && (SideIndex == 4 || SideIndex == 5))
	{
		DistanceToCenter += BoxSize.X * Entry.TopBottomExtraMultiplier;
	}

	// Requirement: Clamp distance between editable min and max
	DistanceToCenter = FMath::Clamp(DistanceToCenter, MinCameraDistance, MaxCameraDistance);

	// Position actor: move it so its camera-space bounds center is at the target distance
	FVector RelativeOffset = Entry.LocationOffset + GlobalLocationOffset + CameraWorldOffset;

	// Ensure the actor center stays within the field of view (correction)
	float MaxY = DistanceToCenter * FMath::Tan(HFOVRad * 0.5f) * 0.85f;
	float MaxZ = DistanceToCenter * FMath::Tan(VFOVRad * 0.5f) * 0.85f;
	RelativeOffset.Y = FMath::Clamp(RelativeOffset.Y, -MaxY, MaxY);
	RelativeOffset.Z = FMath::Clamp(RelativeOffset.Z, -MaxZ, MaxZ);

	FVector TargetBoxCenterInCameraSpace = FVector(DistanceToCenter, 0.f, 0.f) + RelativeOffset;

	FVector BoxCenterWorld = GetActorTransform().TransformPosition(BoxCenter);
	FVector TargetBoxCenterWorld = GetActorTransform().TransformPosition(TargetBoxCenterInCameraSpace);

	FVector Translation = TargetBoxCenterWorld - BoxCenterWorld;
	FVector NewActorLocation = CurrentSpawnedActor->GetActorLocation() + Translation;

	CurrentSpawnedActor->SetActorLocation(NewActorLocation);

	// Sharpness / Focus
	CameraComp->FocusSettings.FocusMethod = ECameraFocusMethod::Tracking;
	CameraComp->FocusSettings.TrackingFocusSettings.ActorToTrack = CurrentSpawnedActor;
	// Focus on the calculated bounds center
	CameraComp->FocusSettings.TrackingFocusSettings.RelativeOffset = CurrentSpawnedActor->GetActorTransform().InverseTransformPosition(BoxCenterWorld);

	UE_LOG(LogEasyShot, Log, TEXT("EasyShot: Target %d Side %d. BoxSize: %s, Distance: %f, Offset: %s, ActorLoc: %s"),
		CurrentTargetIndex, SideIndex, *BoxSize.ToString(), DistanceToCenter, *RelativeOffset.ToString(), *NewActorLocation.ToString());
}

void AEasyShotCineCameraActor::SpawnCurrentTarget()
{
	CleanupCurrentTarget();

	if (!Targets.IsValidIndex(CurrentTargetIndex)) return;

	const FEasyShotTargetEntry& Entry = Targets[CurrentTargetIndex];

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// Spawn with offsets initially
	FVector SpawnLocation = FVector::ZeroVector + Entry.LocationOffset + GlobalLocationOffset;
	FRotator SpawnRotation = Entry.RotationOffset + GlobalRotationOffset;

	AActor* TempActor = nullptr;

	// 1. If an ActorClass is selected
	if (Entry.ActorClass)
	{
		TempActor = GetWorld()->SpawnActor<AActor>(Entry.ActorClass, SpawnLocation, SpawnRotation, SpawnParams);

		if (TempActor)
		{
			UClass* ActorClass = TempActor->GetClass();
			bool bUseSkeletal = true;

			// Reflection: Check if bUseSkeletalMovement (RTSUnitTemplate) is false
			if (FProperty* SkeletalProp = ActorClass->FindPropertyByName(TEXT("bUseSkeletalMovement")))
			{
				if (FBoolProperty* BoolSkeletalProp = CastField<FBoolProperty>(SkeletalProp))
				{
					bUseSkeletal = BoolSkeletalProp->GetPropertyValue_InContainer(TempActor);
				}
			}

			// CASE: ISM mode (Option B: extract the meshes and spawn them in a clean actor)
			if (!bUseSkeletal)
			{
				// Every visible mesh part of the unit, with its transform relative to the actor. Taking only the
				// ISMComponent's mesh (as before, 04.10.2026) dropped multi-part units' other meshes (turret,
				// barrel) and the mesh's own rotation in the blueprint (a transport stood upright).
				struct FIconPart { UStaticMesh* Mesh; FTransform Transform; TArray<UMaterialInterface*> Materials; };
				TArray<FIconPart> Parts;
				// The blueprint's per-slot override materials (e.g. a resource-coloured ring) carry over to the part.
				auto GetOverrides = [](const UStaticMeshComponent* Comp)
				{
					TArray<UMaterialInterface*> Out;
					for (int32 Slot = 0; Slot < Comp->OverrideMaterials.Num(); ++Slot)
					{
						Out.Add(Comp->OverrideMaterials[Slot]);
					}
					return Out;
				};
				const FTransform ActorXform = TempActor->GetActorTransform();
				TArray<UStaticMeshComponent*> MeshComps;
				TempActor->GetComponents<UStaticMeshComponent>(MeshComps, true);
				for (UStaticMeshComponent* SMC : MeshComps)
				{
					if (!SMC || !SMC->GetStaticMesh() || !SMC->IsVisible() || IsIconHelperComponent(SMC))
					{
						continue;
					}
					UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(SMC);
					if (ISM && ISM->GetInstanceCount() > 0)
					{
						for (int32 i = 0; i < ISM->GetInstanceCount(); ++i)
						{
							FTransform InstanceWorld;
							if (ISM->GetInstanceTransform(i, InstanceWorld, /*bWorldSpace=*/true))
							{
								Parts.Add({ SMC->GetStaticMesh(), InstanceWorld.GetRelativeTransform(ActorXform), GetOverrides(SMC) });
							}
						}
					}
					else
					{
						Parts.Add({ SMC->GetStaticMesh(), SMC->GetComponentTransform().GetRelativeTransform(ActorXform), GetOverrides(SMC) });
					}
				}

				if (Parts.Num() > 0)
				{
					TempActor->Destroy(); // Remove complex actor

					// Create a clean actor for the screenshot: one static mesh component per part.
					AStaticMeshActor* MeshActor = GetWorld()->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), SpawnLocation, SpawnRotation, SpawnParams);
					if (MeshActor)
					{
						UStaticMeshComponent* Root = MeshActor->GetStaticMeshComponent();
						Root->SetMobility(EComponentMobility::Movable);
						// The root only carries the actor transform; every part (the first one too) is a child.
						Root->SetStaticMesh(nullptr);
						for (const FIconPart& Part : Parts)
						{
							UStaticMeshComponent* PartComp = NewObject<UStaticMeshComponent>(MeshActor);
							PartComp->SetMobility(EComponentMobility::Movable);
							PartComp->SetStaticMesh(Part.Mesh);
							for (int32 Slot = 0; Slot < Part.Materials.Num(); ++Slot)
							{
								if (Part.Materials[Slot])
								{
									PartComp->SetMaterial(Slot, Part.Materials[Slot]);
								}
							}
							PartComp->SetupAttachment(Root);
							PartComp->SetRelativeTransform(Part.Transform);
							PartComp->RegisterComponent();
							MeshActor->AddInstanceComponent(PartComp);
						}
						CurrentSpawnedActor = MeshActor;
					}
				}
				else
				{
					CurrentSpawnedActor = TempActor; // Fallback
				}
			}
			else
			{
				CurrentSpawnedActor = TempActor; // Normal Skeletal Mesh mode
			}
		}
	}
	// 2. If a mesh is selected directly
	else if (Entry.Mesh)
	{
		AStaticMeshActor* MeshActor = GetWorld()->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), SpawnLocation, SpawnRotation, SpawnParams);
		if (MeshActor)
		{
			MeshActor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
			MeshActor->GetStaticMeshComponent()->SetStaticMesh(Entry.Mesh);
			CurrentSpawnedActor = MeshActor;
		}
	}

	// 3. Visibility and RTS options for the final screenshot actor
	if (CurrentSpawnedActor)
	{
		CurrentSpawnedActor->SetActorHiddenInGame(false);

		// Manage visibility for the screenshot actor
		TArray<USceneComponent*> Components;
		CurrentSpawnedActor->GetComponents<USceneComponent>(Components, true);
		for (USceneComponent* Comp : Components)
		{
			if (Comp)
			{
				// Identify helper components (capsules, arrows, etc.) to hide
				bool bIsHelper = Comp->IsA<UCapsuleComponent>() ||
								 Comp->IsA<UArrowComponent>() ||
								 Comp->GetName().Contains(TEXT("directionForwardVector"));

				if (bIsHelper)
				{
					Comp->SetHiddenInGame(true);
					Comp->SetVisibility(false, false);
				}
				else
				{
					Comp->SetHiddenInGame(false);
					Comp->SetVisibility(true, true);
				}
			}
		}

		// RTS-specific reflection adjustments
		UClass* FinalClass = CurrentSpawnedActor->GetClass();

		if (FProperty* FogProp = FinalClass->FindPropertyByName(TEXT("EnableFog")))
		{
			if (FBoolProperty* BoolFogProp = CastField<FBoolProperty>(FogProp))
				BoolFogProp->SetPropertyValue_InContainer(CurrentSpawnedActor, false);
		}

		if (FProperty* TeamProp = FinalClass->FindPropertyByName(TEXT("IsMyTeam")))
		{
			if (FBoolProperty* BoolTeamProp = CastField<FBoolProperty>(TeamProp))
				BoolTeamProp->SetPropertyValue_InContainer(CurrentSpawnedActor, true);
		}

		UFunction* VisFunc = CurrentSpawnedActor->FindFunction(TEXT("SetCharacterVisibility"));
		if (VisFunc)
		{
			struct FVisParams { bool bDesiredVisibility; };
			FVisParams Params;
			Params.bDesiredVisibility = true;
			CurrentSpawnedActor->ProcessEvent(VisFunc, &Params);
		}
	}
}

void AEasyShotCineCameraActor::CaptureScreenshot()
{
	FString Command = FString::Printf(TEXT("HighResShot %dx%d"), ScreenshotWidth, ScreenshotHeight);
	UKismetSystemLibrary::ExecuteConsoleCommand(GetWorld(), Command, nullptr);

	// Wait 1 second after command to ensure it's captured before we move/cleanup
	GetWorldTimerManager().SetTimer(StepTimerHandle, this, &AEasyShotCineCameraActor::HandlePostScreenshot, 1.0f, false);
}

void AEasyShotCineCameraActor::HandlePostScreenshot()
{
	if (bTakeScreenshotsFromAllSides && (CurrentSideIndex < 5))
	{
		CurrentSideIndex++;
		ProcessNext();
	}
	else
	{
		CleanupCurrentTarget();
		CurrentTargetIndex++;
		CurrentSideIndex = 0;
		// Small delay before spawning next target
		GetWorldTimerManager().SetTimer(StepTimerHandle, this, &AEasyShotCineCameraActor::ProcessNext, 0.5f, false);
	}
}

void AEasyShotCineCameraActor::CleanupCurrentTarget()
{
	if (CurrentSpawnedActor)
	{
		CurrentSpawnedActor->Destroy();
		CurrentSpawnedActor = nullptr;
	}
}

// =====================================================================================
//  ICON GENERATOR
// =====================================================================================

void AEasyShotCineCameraActor::GenerateIcons()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: no world available."));
		return;
	}
	if (Targets.Num() == 0)
	{
		UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: no targets configured."));
		return;
	}

	if (IconSizes.Num() == 0)
	{
		IconSizes.Add(256);
	}
	IconSupersampleFactor = FMath::Clamp(IconSupersampleFactor, 1, 8);

	// Capture resolution is driven by the largest requested icon size (supersampled).
	int32 MaxSize = 0;
	for (int32 S : IconSizes)
	{
		MaxSize = FMath::Max(MaxSize, FMath::Clamp(S, 8, 4096));
	}
	if (MaxSize <= 0) MaxSize = 256;
	const int32 CaptureRes = FMath::Clamp(MaxSize * IconSupersampleFactor, 16, 8192);

	UCineCameraComponent* Cam = GetCineCameraComponent();
	if (!Cam)
	{
		UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: no cine camera component."));
		return;
	}

	// Snapshot the camera state we are about to mutate so we can restore it afterwards.
	const FCameraFilmbackSettings SavedFilmback = Cam->Filmback;
	const float SavedAspect = Cam->AspectRatio;
	const bool SavedConstrain = Cam->bConstrainAspectRatio;
	const ECameraFocusMethod SavedFocusMethod = Cam->FocusSettings.FocusMethod;

	// Square filmback => horizontal FOV == vertical FOV, which matches the square render target the
	// scene capture derives its vertical FOV from. Without this the icon would be vertically mis-framed.
	FCameraFilmbackSettings SquareFilmback = SavedFilmback;
	SquareFilmback.SensorHeight = SquareFilmback.SensorWidth;
	Cam->SetFilmback(SquareFilmback);

	if (!SetupIconRig(CaptureRes))
	{
		UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: failed to set up the capture rig."));
		Cam->SetFilmback(SavedFilmback);
		Cam->AspectRatio = SavedAspect;
		Cam->bConstrainAspectRatio = SavedConstrain;
		return;
	}

	const int32 NumSides = bTakeScreenshotsFromAllSides ? 6 : 1;
	int32 SavedFiles = 0;

	for (int32 ti = 0; ti < Targets.Num(); ++ti)
	{
		CurrentTargetIndex = ti;
		CurrentSideIndex = 0;
		SpawnCurrentTarget();
		if (!CurrentSpawnedActor)
		{
			UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: target %d spawned nothing; skipping."), ti);
			continue;
		}

		for (int32 Side = 0; Side < NumSides; ++Side)
		{
			CurrentSideIndex = Side;
			FrameSpawnedActor(Side, 1.0f);
			PopulateIconShowOnlyList();

			FImage Work;
			if (CaptureAndBuildIconMatte(Work))
			{
				ColorGradeIcon(Work);
				const FString Base = MakeIconBaseName(Targets[ti], ti, bTakeScreenshotsFromAllSides ? Side : -1);
				if (SaveIconImages(Work, Base))
				{
					SavedFiles += IconSizes.Num();
				}
			}
		}

		CleanupCurrentTarget();
	}

	TeardownIconRig();

	// Restore the camera state.
	Cam->SetFilmback(SavedFilmback);
	Cam->AspectRatio = SavedAspect;
	Cam->bConstrainAspectRatio = SavedConstrain;
	Cam->FocusSettings.FocusMethod = SavedFocusMethod;

	FString Dir = IconOutputDir.Path;
	if (Dir.IsEmpty())
	{
		Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Icons"));
	}
	UE_LOG(LogEasyShot, Log, TEXT("EasyShot Icons: done. %d icon file(s) written to %s"), SavedFiles, *Dir);
}

bool AEasyShotCineCameraActor::SetupIconRig(int32 CaptureResolution)
{
	CaptureResolution = FMath::Clamp(CaptureResolution, 16, 8192);

	// Color target: viewport-accurate FINAL color (lit + exposed + tonemapped), 8-bit sRGB.
	IconColorRT = NewObject<UTextureRenderTarget2D>(this);
	if (!IconColorRT)
	{
		return false;
	}
	IconColorRT->RenderTargetFormat = RTF_RGBA8;
	IconColorRT->ClearColor = FLinearColor(0.f, 0.f, 0.f, 0.f);
	IconColorRT->bAutoGenerateMips = false;
	IconColorRT->InitCustomFormat(CaptureResolution, CaptureResolution, PF_B8G8R8A8, /*bForceLinearGamma=*/false);
	IconColorRT->UpdateResourceImmediate(true);

	// Alpha target: SceneColorHDR coverage matte. Background alpha of 1 == inverse-opacity == transparent
	// after the 1-A flip. PF_FloatRGBA is mandatory for ReadFloat16Pixels.
	IconAlphaRT = NewObject<UTextureRenderTarget2D>(this);
	if (!IconAlphaRT)
	{
		return false;
	}
	IconAlphaRT->RenderTargetFormat = RTF_RGBA16f;
	IconAlphaRT->ClearColor = FLinearColor(0.f, 0.f, 0.f, 1.f);
	IconAlphaRT->bAutoGenerateMips = false;
	IconAlphaRT->InitCustomFormat(CaptureResolution, CaptureResolution, PF_FloatRGBA, /*bForceLinearGamma=*/true);
	IconAlphaRT->UpdateResourceImmediate(true);

	IconSceneCapture = NewObject<USceneCaptureComponent2D>(this);
	if (!IconSceneCapture)
	{
		return false;
	}
	IconSceneCapture->SetupAttachment(GetCineCameraComponent());
	IconSceneCapture->RegisterComponent();

	// TextureTarget and CaptureSource are set per-pass (color vs alpha) in CaptureAndBuildIconMatte.
	IconSceneCapture->CompositeMode = SCCM_Overwrite;
	IconSceneCapture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	IconSceneCapture->bCaptureEveryFrame = false;
	IconSceneCapture->bCaptureOnMovement = false;
	IconSceneCapture->bAlwaysPersistRenderingState = true;
	IconSceneCapture->bConsiderUnrenderedOpaquePixelAsFullyTranslucent = true;
	return true;
}

void AEasyShotCineCameraActor::TeardownIconRig()
{
	if (IconSceneCapture)
	{
		IconSceneCapture->DestroyComponent();
		IconSceneCapture = nullptr;
	}
	// The render targets are transient UObjects; drop the references and let GC reclaim them.
	IconColorRT = nullptr;
	IconAlphaRT = nullptr;
}

void AEasyShotCineCameraActor::ApplyIconCaptureSettings()
{
	if (!IconSceneCapture)
	{
		return;
	}

	// Re-apply ShowFlags before every capture. CaptureScene() itself does not rebuild them, but a
	// re-register / PostEditChange (possible via the editor button) would, so this keeps the matte clean.
	FEngineShowFlags& SF = IconSceneCapture->ShowFlags;
	SF.SetFog(false);
	SF.SetBloom(false);
	SF.SetMotionBlur(false);
	SF.SetDepthOfField(false);
	SF.SetTemporalAA(false);
	SF.SetAntiAliasing(false);
	// Lighting / Atmosphere are intentionally left ON so the figure is lit as it is in the level.

	// Exposure: leave at scene default (matches the viewport) unless the user forces a deterministic value.
	FPostProcessSettings& PP = IconSceneCapture->PostProcessSettings;
	if (bIconOverrideExposure)
	{
		PP.bOverride_AutoExposureMethod = true;
		PP.AutoExposureMethod = AEM_Manual;
		PP.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		PP.AutoExposureApplyPhysicalCameraExposure = 0;
		PP.bOverride_AutoExposureBias = true;
		PP.AutoExposureBias = IconExposureBias;
	}
	else
	{
		PP.bOverride_AutoExposureMethod = false;
		PP.bOverride_AutoExposureApplyPhysicalCameraExposure = false;
		PP.bOverride_AutoExposureBias = false;
	}

	if (UCineCameraComponent* Cam = GetCineCameraComponent())
	{
		FMinimalViewInfo View;
		Cam->GetCameraView(0.f, View);
		IconSceneCapture->SetCameraView(View); // copies location, rotation, FOV and projection
	}
}

void AEasyShotCineCameraActor::PopulateIconShowOnlyList()
{
	if (!IconSceneCapture || !CurrentSpawnedActor)
	{
		return;
	}

	IconSceneCapture->ClearShowOnlyComponents();

	TArray<UPrimitiveComponent*> Prims;
	CurrentSpawnedActor->GetComponents<UPrimitiveComponent>(Prims, true);
	for (UPrimitiveComponent* Prim : Prims)
	{
		if (!Prim)
		{
			continue;
		}
		const bool bHelper = Prim->IsA<UCapsuleComponent>() ||
							 Prim->IsA<UArrowComponent>() ||
							 Prim->GetName().Contains(TEXT("directionForwardVector"));
		if (bHelper || !Prim->IsVisible())
		{
			continue;
		}
		IconSceneCapture->ShowOnlyComponent(Prim);
	}
}

bool AEasyShotCineCameraActor::CaptureAndBuildIconMatte(FImage& OutSquareLinear)
{
	if (!IconColorRT || !IconAlphaRT || !IconSceneCapture)
	{
		return false;
	}
	const int32 Res = IconColorRT->SizeX;
	if (Res <= 0)
	{
		return false;
	}
	const int32 N = Res * Res;

	ApplyIconCaptureSettings();
	// Flush pending transform updates to the render proxies so we capture the pose we just set.
	if (UWorld* W = GetWorld())
	{
		W->SendAllEndOfFrameUpdates();
	}

	// --- Pass 1: viewport-accurate COLOR (fully lit, exposed and tonemapped, exactly like the viewport). ---
	IconSceneCapture->TextureTarget = IconColorRT;
	IconSceneCapture->CaptureSource = SCS_FinalColorLDR;
	IconSceneCapture->CaptureScene();

	FTextureRenderTargetResource* ColorRes = IconColorRT->GameThread_GetRenderTargetResource();
	if (!ColorRes)
	{
		return false;
	}
	TArray<FColor> ColorPixels;
	if (!ColorRes->ReadPixels(ColorPixels, FReadSurfaceDataFlags(RCM_UNorm)))
	{
		return false;
	}
	if (ColorPixels.Num() < N)
	{
		return false;
	}

	// Decide the matte source. True alpha is preferred; fall back to the color key if the matte is empty.
	bool bUseColorKey = (IconMatteSource == EEasyShotIconMatte::ColorKey);

	TArray<FFloat16Color> AlphaRaw;
	if (!bUseColorKey)
	{
		// --- Pass 2: clean coverage MATTE (SceneColorHDR carries inverse-opacity in its alpha). ---
		IconSceneCapture->TextureTarget = IconAlphaRT;
		IconSceneCapture->CaptureSource = SCS_SceneColorHDR;
		IconSceneCapture->CaptureScene();

		FTextureRenderTargetResource* AlphaRes = IconAlphaRT->GameThread_GetRenderTargetResource();
		if (!AlphaRes)
		{
			return false;
		}
		if (!AlphaRes->ReadFloat16Pixels(AlphaRaw, FReadSurfaceDataFlags(RCM_MinMax)) || AlphaRaw.Num() < N)
		{
			return false;
		}

		// Empty-matte guard -> optional fallback to the color key.
		const float Thr = IconAlphaThreshold / 255.f;
		int32 Covered = 0;
		for (int32 i = 0; i < N; ++i)
		{
			const float Cov = 1.f - FMath::Clamp(AlphaRaw[i].A.GetFloat(), 0.f, 1.f);
			if (Cov > Thr)
			{
				++Covered;
			}
		}
		if (Covered == 0)
		{
			if (bIconAutoFallbackToColorKey)
			{
				bUseColorKey = true;
				UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: true-alpha matte was empty; using color key for this pose."));
			}
			else
			{
				UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: true-alpha matte empty and fallback disabled; skipping pose."));
				return false;
			}
		}
	}

	// Build the linear working buffer: RGB from the final-color pass (sRGB -> linear), alpha from the matte.
	TArray64<FLinearColor> Pixels;
	Pixels.SetNumUninitialized(N);
	for (int32 i = 0; i < N; ++i)
	{
		Pixels[i] = FLinearColor(ColorPixels[i]); // decodes sRGB -> linear; the FColor alpha is overwritten below
	}

	if (!bUseColorKey)
	{
		for (int32 i = 0; i < N; ++i)
		{
			Pixels[i].A = 1.f - FMath::Clamp(AlphaRaw[i].A.GetFloat(), 0.f, 1.f);
		}
	}
	else
	{
		// Color-key path keys the final color against the (black) background; keep RGB, replace alpha with the mask.
		for (int32 i = 0; i < N; ++i)
		{
			Pixels[i].A = 1.f;
		}
		TArray<uint8> Mask;
		BuildColorKeyMask(Pixels, Res, Res, Mask);
		for (int32 i = 0; i < N; ++i)
		{
			Pixels[i].A = Mask[i] / 255.f;
		}
	}

	// Content bounding box from alpha.
	const float BboxThr = IconAlphaThreshold / 255.f;
	int32 MinX = Res, MinY = Res, MaxX = -1, MaxY = -1;
	for (int32 y = 0; y < Res; ++y)
	{
		for (int32 x = 0; x < Res; ++x)
		{
			if (Pixels[(int64)y * Res + x].A > BboxThr)
			{
				MinX = FMath::Min(MinX, x);
				MaxX = FMath::Max(MaxX, x);
				MinY = FMath::Min(MinY, y);
				MaxY = FMath::Max(MaxY, y);
			}
		}
	}
	if (MaxX < MinX || MaxY < MinY)
	{
		UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: nothing visible after matte; skipping pose."));
		return false;
	}

	const int32 CW = MaxX - MinX + 1;
	const int32 CH = MaxY - MinY + 1;
	const int32 Content = FMath::Max(CW, CH);
	const int32 Pad = FMath::RoundToInt(IconPadFraction * Content);
	const int32 SideLen = Content + 2 * Pad;

	// Crop + centre into a transparent square linear canvas.
	OutSquareLinear = FImage(SideLen, SideLen, 1, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	TArrayView64<FLinearColor> Dst = OutSquareLinear.AsRGBA32F();
	for (FLinearColor& P : Dst)
	{
		P = FLinearColor(0.f, 0.f, 0.f, 0.f);
	}
	const int32 OffX = (SideLen - CW) / 2;
	const int32 OffY = (SideLen - CH) / 2;
	for (int32 y = 0; y < CH; ++y)
	{
		for (int32 x = 0; x < CW; ++x)
		{
			Dst[(int64)(OffY + y) * SideLen + (OffX + x)] = Pixels[(int64)(MinY + y) * Res + (MinX + x)];
		}
	}
	return true;
}

void AEasyShotCineCameraActor::ColorGradeIcon(FImage& InOutLinear) const
{
	TArrayView64<FLinearColor> Px = InOutLinear.AsRGBA32F();
	const float Colorize = FMath::Clamp(IconColorizeAmount, 0.f, 1.f);
	const float Bright = FMath::Max(IconBrightness, 0.f);

	for (FLinearColor& C : Px)
	{
		if (C.A <= 0.f)
		{
			continue;
		}
		FLinearColor Rgb(C.R, C.G, C.B, 1.f);
		if (Colorize > 0.f)
		{
			const float Lum = 0.2126f * C.R + 0.7152f * C.G + 0.0722f * C.B;
			const FLinearColor Colored(IconTint.R * Lum, IconTint.G * Lum, IconTint.B * Lum, 1.f);
			Rgb = FMath::Lerp(Rgb, Colored, Colorize);
		}
		C.R = Rgb.R * Bright;
		C.G = Rgb.G * Bright;
		C.B = Rgb.B * Bright;
	}
}

bool AEasyShotCineCameraActor::SaveIconImages(const FImage& SquareLinear, const FString& BaseName)
{
	FString Dir = IconOutputDir.Path;
	if (Dir.IsEmpty())
	{
		Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Icons"));
	}
	IFileManager::Get().MakeDirectory(*Dir, /*Tree=*/true);

	// Alpha-weighted resize premultiplies RGB by A during filtering, so transparent-but-coloured edge
	// texels cannot bleed a halo -- this replaces the Python erode step for the true-alpha path.
	const FImageCore::EResizeImageFilter Filter =
		MapIconResizeFilter(IconResizeFilter) | FImageCore::EResizeImageFilter::Flag_AlphaWeighted;

	bool bAny = false;
	for (int32 Size : IconSizes)
	{
		const int32 S = FMath::Clamp(Size, 8, 4096);

		FImage Resized;
		FImageCore::ResizeImageAllocDest(SquareLinear, Resized, S, S, ERawImageFormat::RGBA32F, EGammaSpace::Linear, Filter);

		if (bIconApplyAlphaContrast)
		{
			const float Lo = FMath::Min(IconAlphaContrastLow, IconAlphaContrastHigh);
			const float Hi = FMath::Max(IconAlphaContrastLow, IconAlphaContrastHigh) + KINDA_SMALL_NUMBER;
			for (FLinearColor& C : Resized.AsRGBA32F())
			{
				C.A = FMath::SmoothStep(Lo, Hi, C.A);
			}
		}

		// Encode RGB to sRGB and quantise; alpha is coverage and stays linear.
		FImage Out;
		Resized.CopyTo(Out, ERawImageFormat::BGRA8, EGammaSpace::sRGB);

		if (!FImageCore::DetectAlphaChannel(Out))
		{
			UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: '%s' (%dpx) has no transparency; the matte may have failed."), *BaseName, S);
		}

		const FString Path = FPaths::Combine(Dir, BaseName + FString::Printf(TEXT("_%d.png"), S));
		if (FImageUtils::SaveImageByExtension(*Path, Out))
		{
			bAny = true;
			UE_LOG(LogEasyShot, Log, TEXT("EasyShot Icons: saved %s"), *Path);
		}
		else
		{
			UE_LOG(LogEasyShot, Warning, TEXT("EasyShot Icons: failed to save %s"), *Path);
		}
	}
	return bAny;
}

FString AEasyShotCineCameraActor::MakeIconBaseName(const FEasyShotTargetEntry& Entry, int32 TargetIndex, int32 SideIndex) const
{
	FString Name;
	if (Entry.ActorClass)
	{
		Name = Entry.ActorClass->GetName();
		Name.RemoveFromEnd(TEXT("_C"));
	}
	else if (Entry.Mesh)
	{
		Name = Entry.Mesh->GetName();
	}
	else
	{
		Name = TEXT("Target");
	}

	Name = FString::Printf(TEXT("%s_%d"), *Name, TargetIndex);

	if (SideIndex >= 0)
	{
		static const TCHAR* const Sides[6] = { TEXT("front"), TEXT("right"), TEXT("back"), TEXT("left"), TEXT("top"), TEXT("bottom") };
		Name += FString::Printf(TEXT("_%s"), (SideIndex < 6) ? Sides[SideIndex] : TEXT("side"));
	}

	return FPaths::MakeValidFileName(Name);
}

void AEasyShotCineCameraActor::BuildColorKeyMask(const TArray64<FLinearColor>& Pixels, int32 Width, int32 Height, TArray<uint8>& OutMask) const
{
	const int32 N = Width * Height;
	OutMask.SetNumUninitialized(N);

	// Key in sRGB 8-bit space to stay faithful to the Python reference.
	TArray<FColor> Srgb;
	Srgb.SetNumUninitialized(N);
	for (int32 i = 0; i < N; ++i)
	{
		Srgb[i] = Pixels[i].ToFColor(/*bSRGB=*/true);
	}

	auto SampleCorner = [&](int32 x, int32 y) -> FColor
	{
		x = FMath::Clamp(x, 0, Width - 1);
		y = FMath::Clamp(y, 0, Height - 1);
		return Srgb[y * Width + x];
	};

	const int32 Inset = FMath::Clamp(FMath::Min(Width, Height) / 128, 2, 16);
	const FColor Corners[4] =
	{
		SampleCorner(Inset, Inset),
		SampleCorner(Width - 1 - Inset, Inset),
		SampleCorner(Inset, Height - 1 - Inset),
		SampleCorner(Width - 1 - Inset, Height - 1 - Inset)
	};

	const int32 Tol = FMath::Clamp(IconColorKeyTolerance, 0, 255);
	auto LumaDiff = [](const FColor& A, const FColor& B) -> int32
	{
		const int32 dr = FMath::Abs((int32)A.R - (int32)B.R);
		const int32 dg = FMath::Abs((int32)A.G - (int32)B.G);
		const int32 db = FMath::Abs((int32)A.B - (int32)B.B);
		return (dr * 299 + dg * 587 + db * 114) / 1000; // luminance of the abs-difference (matches PIL difference->L)
	};

	// Foreground = differs from EVERY sampled background corner by at least the tolerance.
	for (int32 i = 0; i < N; ++i)
	{
		const FColor& C = Srgb[i];
		bool bFg = true;
		for (int32 k = 0; k < 4; ++k)
		{
			if (LumaDiff(C, Corners[k]) < Tol)
			{
				bFg = false;
				break;
			}
		}
		OutMask[i] = bFg ? 255 : 0;
	}

	// Flood-fill the real background inward from the borders; unreachable background pixels are interior holes.
	if (bIconColorKeyFillHoles)
	{
		TArray<uint8> Reached;
		Reached.Init(0, N);
		TArray<int32> Stack;
		Stack.Reserve(1024);

		auto Push = [&](int32 x, int32 y)
		{
			if (x < 0 || y < 0 || x >= Width || y >= Height) return;
			const int32 Idx = y * Width + x;
			if (OutMask[Idx] == 0 && !Reached[Idx])
			{
				Reached[Idx] = 1;
				Stack.Add(Idx);
			}
		};

		for (int32 x = 0; x < Width; ++x) { Push(x, 0); Push(x, Height - 1); }
		for (int32 y = 0; y < Height; ++y) { Push(0, y); Push(Width - 1, y); }

		while (Stack.Num() > 0)
		{
			const int32 Idx = Stack.Pop(EAllowShrinking::No);
			const int32 x = Idx % Width;
			const int32 y = Idx / Width;
			Push(x - 1, y);
			Push(x + 1, y);
			Push(x, y - 1);
			Push(x, y + 1);
		}

		for (int32 i = 0; i < N; ++i)
		{
			if (OutMask[i] == 0 && !Reached[i])
			{
				OutMask[i] = 255; // interior hole -> fill it
			}
		}
	}

	// Erosion: N passes of a 3x3 min filter to remove haloed edges.
	const int32 Passes = FMath::Clamp(IconColorKeyErosion, 0, 5);
	for (int32 Pass = 0; Pass < Passes; ++Pass)
	{
		TArray<uint8> Src = OutMask;
		for (int32 y = 0; y < Height; ++y)
		{
			for (int32 x = 0; x < Width; ++x)
			{
				uint8 M = 255;
				for (int32 dy = -1; dy <= 1; ++dy)
				{
					for (int32 dx = -1; dx <= 1; ++dx)
					{
						const int32 nx = FMath::Clamp(x + dx, 0, Width - 1);
						const int32 ny = FMath::Clamp(y + dy, 0, Height - 1);
						M = FMath::Min(M, Src[ny * Width + nx]);
					}
				}
				OutMask[y * Width + x] = M;
			}
		}
	}
}
