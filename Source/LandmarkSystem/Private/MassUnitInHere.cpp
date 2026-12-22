// Copyright 2026 Winyunq. All Rights Reserved.

#include "MassUnitInHere.h"
#include "LandmarkUnitScale.h"

#include "Components/StaticMeshComponent.h"
#include "DataAssets/MassBattleAgentConfigDataAsset.h"
#include "EngineUtils.h"
#include "Fragments/Health.h"
#include "Fragments/HealthBar.h"
#include "FuncLibs/MassBattleFuncLib.h"
#include "LandmarkSubsystem.h"
#include "LandmarkSettings.h"
#include "MassBattleEnums.h"
#include "MassBattleStructs.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassEntityTypes.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"
#include "Rendering/MassBattleAgentRenderer.h"
#include "RTSMoveNavigationProvider.h"
#include "RTSInputPanelSettings.h"
#include "Subsystems/MassBattleNetworkSubsystem.h"

AMassUnitInHere::AMassUnitInHere()
{
	PrimaryActorTick.bCanEverTick = false;
	PreviewMeshComponent = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PreviewMesh"));
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	PreviewMeshComponent->SetupAttachment(RootComponent);
	PreviewMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PreviewMeshComponent->SetCastShadow(true);
}

EUnitHereScalePreset AMassUnitInHere::GetResolvedScalePreset() const
{
    if (ScalePreset != EUnitHereScalePreset::Automatic || !AgentConfig)
    {
        return ScalePreset;
    }
    // Legacy infantry assets are not all registered in the RTS protocol yet.
    // Their existing canonical content family is authoritative, not their proxy SubType.
    if (AgentConfig->GetPathName().StartsWith(TEXT("/Game/Unit/Actor/Army/Infantry/")))
    {
        return EUnitHereScalePreset::Infantry;
    }
    const FRTSMassUnitTypeProtocol* Protocol = RTSUnitTypeProtocol::FindByNetworkKeyOrSubType(
        RTSUnitTypeProtocol::GetSettings(), FName(*AgentConfig->GetPathName()), AgentConfig->SubType.Index);
    if (!Protocol)
    {
        return EUnitHereScalePreset::Automatic;
    }
    const FName ClassName = Protocol->UnitTypeTag.GetTagName();
    if (ClassName == TEXT("RTS.UnitClass.Infantry") || ClassName == TEXT("RTS.UnitClass.Officer"))
    {
        return EUnitHereScalePreset::Infantry;
    }
    if (ClassName == TEXT("RTS.UnitClass.Air"))
    {
        return EUnitHereScalePreset::Aircraft;
    }
    if (ClassName == TEXT("RTS.UnitClass.Naval"))
    {
        return EUnitHereScalePreset::Ship;
    }
    if (ClassName == TEXT("RTS.UnitClass.Armor"))
    {
        // Same canonical tank family used by RTSUnitTypeProtocol defaults.
        return Protocol->UnitAssetPath.StartsWith(TEXT("/Game/Unit/Actor/Army/Tank/"))
            ? EUnitHereScalePreset::Tank : EUnitHereScalePreset::Vehicle;
    }
    return EUnitHereScalePreset::Automatic;
}

double AMassUnitInHere::GetResolvedScaleFactor() const
{
    const EUnitHereScalePreset Preset = GetResolvedScalePreset();
    return Preset == EUnitHereScalePreset::Custom ? ScaleFactor : LandmarkUnitScale::GetPresetFactor(Preset);
}

int32 AMassUnitInHere::GetResolvedScaleIterations() const
{
    return static_cast<int32>(bOverrideScaleLevel
        ? ScaleLevel : ULandmarkSettings::Get()->UnitHereDefaultScaleLevel);
}

int32 AMassUnitInHere::GetResolvedQuantity() const
{
    if (!bUseSourceQuantity)
    {
        return FMath::Max(1, Quantity);
    }
    return LandmarkUnitScale::ConvertRawQuantityToEntities(
        SourceQuantity,
        GetResolvedScalePreset(),
        GetResolvedScaleIterations(),
        ScaleFactor);
}

void AMassUnitInHere::RefreshQuantity()
{
    if (bUseSourceQuantity)
    {
        Quantity = GetResolvedQuantity();
    }
}

void AMassUnitInHere::PostLoad()
{
    Super::PostLoad();
    RefreshQuantity();
}

void AMassUnitInHere::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	RefreshQuantity();
	UpdatePreview();
}

void AMassUnitInHere::UpdatePreview()
{
	if (!PreviewMeshComponent)
	{
		return;
	}
	if (RootComponent == PreviewMeshComponent)
	{
		USceneComponent* SceneRoot = Cast<USceneComponent>(GetDefaultSubobjectByName(TEXT("SceneRoot")));
		if (!SceneRoot)
		{
			return;
		}
		const FTransform ActorTransform = GetActorTransform();
		SetRootComponent(SceneRoot);
		SceneRoot->SetWorldTransform(ActorTransform);
		PreviewMeshComponent->AttachToComponent(SceneRoot, FAttachmentTransformRules::KeepWorldTransform);
	}
	if (!AgentConfig)
	{
		PreviewMeshComponent->SetStaticMesh(nullptr);
		return;
	}
	TSubclassOf<AMassBattleAgentRenderer> RendererClass = AgentConfig->Visualize.RendererClass.LoadSynchronous();
	if (!RendererClass)
	{
		PreviewMeshComponent->SetStaticMesh(nullptr);
		return;
	}
	if (const AMassBattleAgentRenderer* CDO = RendererClass->GetDefaultObject<AMassBattleAgentRenderer>())
	{
		PreviewMeshComponent->SetStaticMesh(CDO->AgentMesh);
		FTransform PreviewTransform = CDO->Offset;
		PreviewTransform.SetTranslation(PreviewTransform.GetTranslation() * AgentConfig->Scaling.Scale);
		PreviewTransform.SetScale3D(PreviewTransform.GetScale3D() * AgentConfig->Scaling.Scale);
		PreviewMeshComponent->SetRelativeTransform(PreviewTransform);
	}
}

void AMassUnitInHere::BeginPlay()
{
	Super::BeginPlay();
	if (PreviewMeshComponent)
	{
		PreviewMeshComponent->SetHiddenInGame(true);
	}
	if (!bLevelUnitsInitialized)
	{
		InitializeLevelUnits(false);
	}
}

int32 AMassUnitInHere::InitializeAllLevelUnits(UWorld& World)
{
	TArray<AMassUnitInHere*> Placements;
	for (TActorIterator<AMassUnitInHere> It(&World); It; ++It)
	{
		if (It->bSpawnEnabled && !It->IsTemplate())
		{
			Placements.Add(*It);
		}
	}
	Placements.Sort([](const AMassUnitInHere& A, const AMassUnitInHere& B)
	{
		return A.GetFName().LexicalLess(B.GetFName());
	});

	int32 CompletedFormations = 0;
	int64 CompletedEntities = 0;
	for (AMassUnitInHere* Placement : Placements)
	{
		const int32 PlacementQuantity = Placement->GetResolvedQuantity();
		if (Placement->InitializeLevelUnits(true))
		{
			++CompletedFormations;
			CompletedEntities += PlacementQuantity;
		}
	}
	// Project systems may add deterministic map-authored entities (for example
	// national government objectives) only while this shared Tick-0 scope is
	// still active. Runtime synchronous spawning is intentionally rejected in
	// network play outside the level-initialization or command scope.
	if (ULandmarkSubsystem* Landmarks = World.GetSubsystem<ULandmarkSubsystem>())
	{
		Landmarks->NotifyMapInitializationReady();
	}
	UE_LOG(LogTemp, Display,
		TEXT("MassUnitInHere LEVEL_INIT completed %d/%d formations (%lld entities) before network simulation."),
		CompletedFormations,
		Placements.Num(),
		static_cast<long long>(CompletedEntities));
	return CompletedFormations;
}

bool AMassUnitInHere::InitializeLevelUnits(const bool bForceSynchronous)
{
	if (bLevelUnitsInitialized)
	{
		return true;
	}

	if (!bSpawnEnabled)
	{
		UE_LOG(LogTemp, Log, TEXT("MassUnitInHere [%s] spawn disabled; skipping Mass spawn."), *GetName());
		Destroy();
		bLevelUnitsInitialized = true;
		return true;
	}

	UWorld* World = GetWorld();
	if (!World || !AgentConfig)
	{
		Destroy();
		return false;
	}

	// Network peers must reach this actor through InitializeAllLevelUnits while
	// the Tick-0 scope is active. BeginPlay is only a standalone/fallback path.
	if (!bForceSynchronous && World->GetNetMode() != NM_Standalone)
	{
		if (PreviewMeshComponent)
		{
			PreviewMeshComponent->SetHiddenInGame(true);
		}
		UE_LOG(LogTemp, Error,
			TEXT("MassUnitInHere [%s] missed Tick-0 level initialization; runtime spawn rejected."),
			*GetName());
		return false;
	}
	const FSoftObjectPath BaseConfig(AgentConfig->GetPathName());
	const FSoftObjectPath CountryConfig = RTSUnitTypeProtocol::ResolveFactionUnitConfig(this, Team, BaseConfig);
	if (CountryConfig.IsNull())
	{
		return false;
	}
	if (CountryConfig != BaseConfig)
	{
		if (UMassBattleAgentConfigDataAsset* Variant = Cast<UMassBattleAgentConfigDataAsset>(CountryConfig.TryLoad()))
		{
			AgentConfig = Variant;
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("MassUnitInHere [%s] faction config missing: %s"),
				*GetName(), *CountryConfig.ToString());
		}
	}
	const int32 SafeQuantity = GetResolvedQuantity();
	if (SafeQuantity < 0)
	{
		UE_LOG(LogTemp, Error, TEXT("MassUnitInHere [%s] invalid source quantity, coefficient or scale level."), *GetName());
		return false;
	}
	bLevelUnitsInitialized = true;
	if (SafeQuantity == 0)
	{
		UE_LOG(LogTemp, Display, TEXT("MassUnitInHere [%s] level spawn completed: Spawned=0 Team=%d."), *GetName(), Team);
		Destroy();
		return true;
	}

	FAgentSpawnRectangleShapeData Shape;
	const float SideCount = FMath::CeilToFloat(FMath::Sqrt(static_cast<float>(SafeQuantity)));
	// A one-unit placement actor is a point placement, not a one-cell formation.
	// A Region equal to Spacing produces four candidates at +/-Spacing/2 and the
	// Mass spawner chooses one of them, so repeated UnitHere runs visibly jitter.
	// An invalid/zero region follows MassBattleFrame's documented origin path.
	const float RegionSize = SafeQuantity == 1
		? 0.0f
		: FMath::Max(SpawnSpacing, (SideCount - 1.0f) * SpawnSpacing);
	Shape.Region = FVector2D(RegionSize, RegionSize);
	Shape.Spacing = FVector2D(SpawnSpacing, SpawnSpacing);

	FVector SpawnLocation = GetActorLocation();
	FRTSMoveNavigationProviderRegistry::ResolveInitialSpawnLocation(
		this,
		AgentConfig,
		SpawnLocation,
		0.0f,
		SpawnLocation);

	if (!bForceSynchronous && bDeferLargeSpawns
		&& SafeQuantity > FMath::Max(1, AgentsPerSpawnStep))
	{
		const int32 SpawnStepCount = FMath::CeilToInt(
			static_cast<float>(SafeQuantity) / static_cast<float>(FMath::Max(1, AgentsPerSpawnStep)));
		const int32 Substeps = FMath::Max(1, SpawnStepCount - 1);

		FOnAgentSpawnFinished OnFinished;
		OnFinished.BindDynamic(this, &AMassUnitInHere::HandleDeferredSpawnFinished);
		UMassBattleFuncLib::SpawnAgentsByConfigRectangularDeferred(
			this,
			AgentConfig,
			SafeQuantity,
			Team,
			SpawnLocation,
			Shape,
			FVector2D::ZeroVector,
			EInitialRotation::CustomRotation,
			GetActorRotation(),
			FSpawnerMult(),
			true,
			Substeps,
			OnFinished);

		UE_LOG(LogTemp, Log,
			TEXT("MassUnitInHere [%s] deferred spawn submitted: Quantity=%d Team=%d Steps=%d."),
			*GetName(), SafeQuantity, Team, SpawnStepCount);
		return true;
	}

	const TArray<FEntityHandle> SpawnedEntities = UMassBattleFuncLib::SpawnAgentsByConfigRectangular(
		this,
		AgentConfig,
		SafeQuantity,
		Team,
		SpawnLocation,
		Shape,
		FVector2D::ZeroVector,
		EInitialRotation::CustomRotation,
		GetActorRotation());

	ApplySpawnOverrides(SpawnedEntities);
	UE_LOG(LogTemp, Display,
		TEXT("MassUnitInHere [%s] level spawn completed: Spawned=%d Team=%d."),
		*GetName(), SpawnedEntities.Num(), Team);
	Destroy();
	return SpawnedEntities.Num() == SafeQuantity;
}

void AMassUnitInHere::HandleDeferredSpawnFinished(const TArray<FEntityHandle>& SpawnedEntities)
{
	ApplySpawnOverrides(SpawnedEntities);
	UE_LOG(LogTemp, Log,
		TEXT("MassUnitInHere [%s] deferred spawn completed: Spawned=%d Team=%d."),
		*GetName(), SpawnedEntities.Num(), Team);
	Destroy();
}

AMassUnitInHere::FResolveSpawnBehavior& AMassUnitInHere::OnResolveSpawnBehavior()
{
	static FResolveSpawnBehavior Resolver;
	return Resolver;
}

void AMassUnitInHere::ApplySpawnOverrides(const TArray<FEntityHandle>& SpawnedEntities)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (SpawnedEntities.IsEmpty())
	{
		return;
	}

	const FResolveSpawnBehavior& Resolver = OnResolveSpawnBehavior();
	const FSpawnBehavior SpawnBehavior = Resolver.IsBound() ? Resolver.Execute(*this) : FSpawnBehavior();
	if (SpawnBehavior || HealthOverride > 0.f || bOverrideHealthBarVisibility)
	{
		if (UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>())
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			for (const FEntityHandle& Handle : SpawnedEntities)
			{
				if (SpawnBehavior)
				{
					SpawnBehavior(EntityManager, Handle);
				}
				else if (HealthOverride > 0.f)
				{
					if (FHealth* HealthFragment = EntityManager.GetFragmentDataPtr<FHealth>(Handle))
					{
						HealthFragment->Maximum = HealthOverride;
						HealthFragment->Current = HealthOverride;
					}
				}

				if (bOverrideHealthBarVisibility)
				{
					if (FHealthBar* HealthBarFragment = EntityManager.GetFragmentDataPtr<FHealthBar>(Handle))
					{
						HealthBarFragment->bShowHealthBar = bShowHealthBarByDefault;
						HealthBarFragment->bShowOnSelected = bShowHealthBarOnSelected;
						HealthBarFragment->HideOnFullHealth = true;
						HealthBarFragment->Opacity = 0.0f;
					}
				}
			}
		}
	}
}
