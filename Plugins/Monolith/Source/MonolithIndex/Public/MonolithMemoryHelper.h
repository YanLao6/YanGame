#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformMemory.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMonolithMemory, Log, All);

class UPackage;

enum class EMonolithMemoryPressure : uint8
{
	None,
	Soft,
	Critical
};

enum class EMonolithMemoryPressureAction : uint8
{
	Proceed,
	CleanupAndReassess,
	Stop
};

/** Values used to classify memory pressure. */
struct MONOLITHINDEX_API FMonolithMemorySnapshot
{
	uint64 ProcessPrivateMB = 0;
	uint64 AvailablePhysicalMB = 0;
	uint64 TotalPhysicalMB = 0;
	uint64 GPUBudgetMB = 0;
	uint64 GPUUsedMB = 0;
	bool bHasGPUStats = false;
};

/**
 * Helper utilities for memory management during indexing.
 * Provides memory monitoring, garbage collection, and package unloading.
 */
struct MONOLITHINDEX_API FMonolithMemoryHelper
{
	/**
	 * Get the current process memory usage in megabytes.
	 * Uses the platform process-memory metric (private committed bytes on Windows).
	 */
	static SIZE_T GetCurrentMemoryUsageMB();

	/**
	 * Get available physical memory in megabytes.
	 */
	static SIZE_T GetAvailableMemoryMB();

	/**
	 * Check if process memory usage exceeds the given budget and throttling is needed.
	 * Used by the deep pass and per-indexer batches. Deliberately does NOT include
	 * the system-RAM headroom or VRAM checks of ClassifyMemoryPressure (level pass only).
	 * @param BudgetMB Maximum memory budget in megabytes
	 * @return true if current usage exceeds budget and we should throttle
	 */
	static bool ShouldThrottle(SIZE_T BudgetMB);

	/** Capture process/system memory and, on the game thread, available RHI budget data. */
	static FMonolithMemorySnapshot CaptureMemorySnapshot(bool bIncludeGPUStats);

	/** Classify a snapshot for the level pass (process budget, free RAM headroom, VRAM). Critical pressure blocks the next map load. */
	static EMonolithMemoryPressure ClassifyMemoryPressure(const FMonolithMemorySnapshot& Snapshot, SIZE_T BudgetMB);

	/** Choose the next admission step after a pressure sample. */
	static EMonolithMemoryPressureAction GetPressureAction(EMonolithMemoryPressure Pressure, bool bCleanupAttempted);

	/**
	 * Force garbage collection to free unreferenced objects.
	 * @param bFullPurge If true, performs a full purge including package unloading.
	 *                   If false, performs incremental GC which is faster but less thorough.
	 */
	static void ForceGarbageCollection(bool bFullPurge = false);

	/**
	 * Attempt to unload the package containing the given asset.
	 * Marks the package for GC - actual unload happens on next GC cycle.
	 * @param Asset The asset whose package should be unloaded
	 * @param bWasAlreadyLoaded true if the asset/package was resident BEFORE this
	 *        indexing pass loaded it. When true this is a no-op: the object is
	 *        referenced elsewhere and stripping RF_Standalone would strand it (issue #81).
	 * @return true if the package was successfully marked for unload
	 */
	static bool TryUnloadPackage(UObject* Asset, bool bWasAlreadyLoaded);

	/**
	 * Release packages created by one indexing load and flush deferred render/RHI deletion.
	 * The caller must exclude resident packages. RF_Standalone is restored on survivors.
	 */
	static bool ReleasePackagesLoadedForIndexing(const TArray<UPackage*>& Packages);

	/** No-op compatibility seam. Batches yield by returning to the editor loop. */
	static void YieldToEditor();

	/**
	 * Log current memory statistics at the given log verbosity.
	 * @param Context Description of when this log is being made (e.g., "after batch 10")
	 */
	static void LogMemoryStats(const FString& Context);

	/** Return whether available system RAM is below 2 GB (deep-pass emergency check). */
	static bool IsMemoryCritical();

	// ---- RAM tier auto-detect (v0.13.0) ----

	/**
	 * Get installed physical RAM in whole gigabytes. Used to auto-detect the
	 * memory-budget tier for low-spec machines.
	 */
	static int32 GetInstalledRamGB();

	/** Convert physical bytes to the nearest advertised RAM tier (31.8 GiB -> 32 GB). */
	static int32 RoundPhysicalBytesToRamGB(uint64 TotalPhysicalBytes);

	/**
	 * Returns the memory budget in MB, resolving the auto-detect sentinel (0)
	 * via a RAM-based tier:
	 *   64+ GB -> 32768 MB    32+ GB -> 16384 MB
	 *   16+ GB -> 6144 MB     <16 GB -> 3072 MB
	 * Override via Project Settings > Monolith > Indexing > Performance.
	 */
	static int32 GetResolvedMemoryBudgetMB();

	/**
	 * Returns the deep-index batch size, resolving the auto-detect sentinel (0)
	 * via a RAM-based tier (32+ GB -> 8, 16 GB -> 4, <16 -> 2).
	 */
	static int32 GetResolvedDeepIndexBatchSize();

	/**
	 * Returns the post-pass batch size, resolving the auto-detect sentinel (0)
	 * via an RAM-based tier (32+ GB -> 4, 16 GB -> 2, <16 -> 1).
	 */
	static int32 GetResolvedPostPassBatchSize();

	/**
	 * Log the resolved tier info once per editor session. Subsequent calls are no-ops.
	 */
	static void LogTierStartupOnce();
};
