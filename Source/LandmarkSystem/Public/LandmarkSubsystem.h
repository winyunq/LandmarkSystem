#pragma once

#include "CoreMinimal.h"
#include "CanvasItem.h"
#include "Curves/CurveFloat.h"
#include "Subsystems/WorldSubsystem.h"
#include "LandmarkTypes.h"
#include "MassAPIStructs.h"
#include "LandmarkSubsystem.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogLandmarkSystem, Log, All);
DECLARE_MULTICAST_DELEGATE_FourParams(
	FOnLandmarkTeamChangeRequestedNative,
	const FLandmarkInstanceData&,
	int32,
	int32,
	bool&);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnLandmarkTeamChangedNative, const FLandmarkInstanceData&, int32, int32);
DECLARE_MULTICAST_DELEGATE(FOnLandmarksInitializedNative);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnLandmarkVictoryPointsDeltaNative, int32, int32);

struct FRTSSelectionView;
struct FRTSUnitData;
class ALandscapeProxy;
class UFont;
class UStaticMesh;

/**
 * ULandmarkSubsystem
 * 
 * 地标系统核心子系统。
 * - 从 JSON 加载地标数据 (Landmark = HUD 层)
 * - 基于配置批量生成城市 Mass 实体 (City = 渲染层)
 * - 两者通过 XY 坐标 + FLandmarkFragment 铆钉
 */
UCLASS()
class LANDMARKSYSTEM_API ULandmarkSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override;

	void SerializeWorldSnapshot(FArchive& Ar, TFunctionRef<void(FEntityHandle&)> Entity);

	/** Pre-transfer veto hook. Listeners may set bAllowTransfer to false. */
	FOnLandmarkTeamChangeRequestedNative OnLandmarkTeamChangeRequestedNative;

	/** Native notification used by the game economy when a Mass city changes owner. */
	FOnLandmarkTeamChangedNative OnLandmarkTeamChangedNative;

	/** Fired once all map-authored landmark, city, and level-unit initialization is complete. */
	FOnLandmarksInitializedNative OnLandmarksInitializedNative;

	/** City-owned score changes; subscribers receive the already resolved team and delta. */
	FOnLandmarkVictoryPointsDeltaNative OnVictoryPointsDeltaNative;
	FOnLandmarksInitializedNative OnVictoryPointsResetNative;
	FOnLandmarksInitializedNative OnVictoryPointsSettledNative;
	void ReportVictoryPointsTransfer(const FLandmarkInstanceData& Data, int32 PreviousTeam, int32 NewTeam);
	void ReportVictoryPointsDelta(const FLandmarkInstanceData& Data, int32 Sign);

	/** True while/after map-authored entities are ready for deterministic Tick-0 extensions. */
	bool IsMapInitializationReady() const { return bMapInitializationReady; }

	/** Called once by the level-unit initializer while its shared Tick-0 scope is active. */
	void NotifyMapInitializationReady();

	// --- Registration API ---
	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem")
	void RegisterLandmark(const FLandmarkInstanceData& Data);

	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem")
	void UpdateLandmark(const FString& ID, const FLandmarkInstanceData& NewData);

	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem")
	void UnregisterLandmark(const FString& ID);

	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem")
	void UnregisterAll();

	// --- File I/O ---
	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem")
	bool LoadLandmarksFromFile(const FString& FileName);

	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem")
	bool SaveLandmarksToFile(const FString& FileName, const TArray<FLandmarkInstanceData>& DataToSave);

	// --- Runtime API ---
	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem")
	void UpdateCameraState(const FVector& CameraLocation, const FRotator& CameraRotation, float FOV, float ZoomFactor);

	/**
	 * @brief 复用引擎 Canvas 字形批处理提交已排版文字，避免在项目层另写逐字绘制流程。
	 */
	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem")
	void DrawLandmarks(class UCanvas* InCanvas);

	void GetVisibleLandmarks(TArray<FLandmarkInstanceData>& OutVisibleLandmarks, TArray<FVector2D>& OutScreenPositions, TArray<float>& OutScales, TArray<float>& OutAlphas);

	// --- Command Grid Mapping ---
	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem")
	void RegisterTypeGrid(const FString& Type, class URTSCommandGridAsset* GridAsset);

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "LandmarkSystem")
	class URTSCommandGridAsset* GetGridByType(const FString& Type) const;

	/** 根据 Mass 实体句柄反向查询城市类型 */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "LandmarkSystem")
	FString FindTypeByEntity(FEntityHandle Handle) const;

	/** Resolve one landmark name; an empty culture uses the Name loaded from the selected JSON. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "LandmarkSystem|Localization")
	FString GetLandmarkDisplayName(
		const FString& LandmarkID,
		const FString& CultureName = FString()) const;

	/** Set an optional lookup override; pass empty to use the selected culture JSON again. */
	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem|Localization")
	void SetLocalNameCultureOverride(const FString& CultureName);

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "LandmarkSystem|Localization")
	FString GetLocalNameCultureOverride() const { return LocalNameCultureOverride; }

	/** Runtime lookup helpers for pure-Mass city gameplay (no Actor per city required). */
	const FLandmarkInstanceData* FindLandmarkByEntity(FEntityHandle Handle) const;
	FLandmarkInstanceData* FindMutableLandmarkByEntity(FEntityHandle Handle);
	const FLandmarkInstanceData* FindLandmarkByID(const FString& ID) const;
	FLandmarkInstanceData* FindMutableLandmarkByID(const FString& ID);
	const TMap<FString, FLandmarkInstanceData>& GetRegisteredLandmarks() const { return RegisteredLandmarks; }

	/// @brief 获取全图所有已注册城市的权威只读列表（按 ID 稳定排序，O(1) 零拷贝）
	const TArray<const FLandmarkInstanceData*>& GetAllCities() const { return AllCities; }

	/// @brief 获取指定阵营当前拥有的全部城市权威只读列表（按 ID 稳定排序，O(1) 零拷贝，仅在注册/变更/占领时增量维护）
	const TArray<const FLandmarkInstanceData*>& GetCitiesForTeam(int32 TeamIndex) const;

	/** Returns all registered landmarks currently owned by TeamIndex. */
	TArray<FLandmarkInstanceData> GetLandmarksForTeam(int32 TeamIndex) const;

	/** Returns all registered landmarks currently owned by any team in TeamIndices. */
	TArray<FLandmarkInstanceData> GetLandmarksForTeams(TConstArrayView<int32> TeamIndices) const;
	uint32 GetLandmarkRevision() const { return LandmarkRevision; }
	void SetCapitalCity(const FString& LandmarkID, int32 TeamIndex);

	/**
	 * Resolve an XY point against the map's Landscape heightfield directly.
	 * This deliberately bypasses world collision so decorative water planes and
	 * other WorldStatic actors cannot become city or unit ground.
	 */
	bool ResolveLandscapeGroundLocation(
		const FVector& InLocation,
		FVector& OutGroundLocation) const;
	bool IsLandscapeGroundActor(const AActor* Actor) const;

	/** Change a live Mass city's owner while keeping its fragment, tags and HUD data in sync. */
	UFUNCTION(BlueprintCallable, Category = "LandmarkSystem|Ownership")
	bool TransferLandmarkTeam(const FString& LandmarkID, int32 NewTeamIndex);

	/** Called only by the city FDyingTag observer; restores and transfers one city. */
	bool CaptureCityFromLethalDamage(
		FEntityHandle CityEntity,
		int32 CapturingTeamIndex);

	UFUNCTION(BlueprintPure, Category = "LandmarkSystem|Economy")
	float GetFactoryBuildCost(const FString& Type) const;
	float GetFactoryMaterialCost(const FString& Type) const;

	UFUNCTION(BlueprintPure, Category = "LandmarkSystem|Economy")
	float GetGDPPerFactoryPerSettlement(const FString& Type) const;

	/** Development-only validation hook used by Landmark.DebugCaptureFirstCity. */
	bool DebugCaptureFirstCity(int32 CapturingTeam);

	// --- Configuration ---
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "LandmarkSystem")
	FRuntimeFloatCurve ScaleCurve;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "LandmarkSystem")
	FRuntimeFloatCurve AlphaCurve;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "LandmarkSystem")
	TObjectPtr<UFont> NameFont;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "LandmarkSystem")
	TObjectPtr<UFont> VPFont;

protected:
	UPROPERTY()
	TMap<FString, FLandmarkInstanceData> RegisteredLandmarks;

	TArray<FString> VisibleLandmarkIDs;
	TArray<FVector2D> CachedScreenPositions;
	TArray<float> CachedScales;
	TArray<float> CachedAlphas;

	UPROPERTY()
	TMap<FString, TObjectPtr<class URTSCommandGridAsset>> TypeGridAssets;

	TMap<FIntPoint, TArray<FString>> SpatialGrid;
	TArray<TWeakObjectPtr<ALandscapeProxy>> LandscapeGroundSources;

	float SpatialCellSize = 10000.0f;
	void RebuildSpatialGrid();

private:
	// Only visible labels retain glyph runs; their glyph textures use the engine font cache.
	struct FLandmarkText
	{
		FString NameText;
		FString VictoryPointsText;
		const UFont* NameTypeface = nullptr;
		const UFont* VictoryPointsTypeface = nullptr;
		TOptional<FCanvasShapedTextItem> Name;
		TOptional<FCanvasShapedTextItem> VictoryPoints;
		FVector2D NameSize = FVector2D::ZeroVector;
		FVector2D VictoryPointsSize = FVector2D::ZeroVector;
		uint64 LastDrawFrame = 0;
	};
	TMap<FString, FLandmarkText> LandmarkText;
	uint64 LandmarkTextDrawFrame = 0;
	void PrepareLandmarkText(const FString& ID, const FLandmarkInstanceData& Data);
	void RebuildLandmarkText();

	bool bMapInitializationReady = false;
	/** 批量生成所有城市类型的 Mass 实体，通过 ULandmarkSettings 读取配置 */
	void BatchSpawnAllCities();
	void CacheLandscapeGroundSources(UWorld& World);
	void ResolveUnspecifiedLandmarkHeights();

	/** 按类型名批量生成一组城市实体，返回句柄数组 */
	TArray<FEntityHandle> BatchSpawnCityType(const FString& TypeName, const TArray<FVector>& Locations, int32 Team = 0);

	FVector LastCameraLoc;
	FRotator LastCameraRot;
	float LastZoomFactor = 0.5f;
	int32 ActiveFlagSetIndex = 0;
	bool bCityFlagMaterialConfigured = false;
	FString LocalNameCultureOverride;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> ActiveCityRuntimeMesh;

	/** Gameplay City -> attached visual flag Agent. The gameplay entity keeps the one-cell base. */
	TMap<FEntityHandle, FEntityHandle> CityFlagEntities;

	/** Previous gameplay health used to mirror real damage onto the visual-only flag Agent. */
	TMap<FEntityHandle, float> CityHealthSamples;

	/// 全图已注册城市权威索引（按 ID 升序）
	TArray<const FLandmarkInstanceData*> AllCities;
	/// 按阵营分桶的城市权威索引（每桶按 ID 升序，归属变更时增量迁移）
	TMap<int32, TArray<const FLandmarkInstanceData*>> CitiesByTeam;
	/// 批量加载地标期间延迟重建索引，加载结束后统一重建一次
	bool bDeferCityIndexRebuild = false;

	void RebuildCityIndices();
	void MoveCityIndexEntry(const FLandmarkInstanceData* Landmark, int32 PreviousTeam, int32 NewTeam);

	FDelegateHandle CommandGridResolverHandle;
	FDelegateHandle UnitDataEnricherHandle;
	uint32 LandmarkRevision = 1;

	void BumpLandmarkRevision();
	void ResolveMassCommandGrid(UObject* WorldContextObject, const FString& ActiveKey, const FRTSSelectionView& SelectionView, class URTSCommandGridAsset*& OutGrid);
	void EnrichMassUnitData(UObject* WorldContextObject, const FEntityHandle& Entity, FRTSUnitData& Data);
	void ConfigureCityFlagMaterialIfReady();
	void SyncCityFlagHitAnimations();
	void UpdateCityFlagTeam(const FEntityHandle& CityEntity, int32 NewTeamIndex);
	void TriggerCityFlagUpdateAnimation(const FEntityHandle& Entity);
	void TriggerCityFlagHitAnimation(const FEntityHandle& Entity);
	FString ResolveLandmarkDisplayName(
		const FLandmarkInstanceData& Data,
		const FString& CultureName = FString()) const;
	void ApplyCityNameLocalizationTable(
		const FString& LandmarkFileName,
		TArray<FLandmarkInstanceData>& Landmarks) const;

	bool ProjectWorldLocationToScreen(const FVector& WorldLocation, FVector2D& OutScreenPosition) const;
};
