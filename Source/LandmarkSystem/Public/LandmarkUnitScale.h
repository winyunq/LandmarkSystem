// Copyright 2026 Winyunq. All Rights Reserved.

#pragma once

#include "MassUnitInHere.h"

namespace LandmarkUnitScale
{
	inline double GetPresetFactor(EUnitHereScalePreset Preset)
	{
		switch (Preset)
		{
		case EUnitHereScalePreset::Infantry: return 16.0;
		case EUnitHereScalePreset::Vehicle: return 8.0;
		case EUnitHereScalePreset::Aircraft: return 4.0;
		case EUnitHereScalePreset::Tank: return 2.0;
		case EUnitHereScalePreset::Ship: return 1.0;
		default: return 0.0;
		}
	}

	inline int32 ConvertRawQuantityToEntities(
		const int64 SourceQuantity,
		const EUnitHereScalePreset Preset,
		const int32 Iterations,
		const double CustomFactor = 0.0)
	{
		const double Factor = Preset == EUnitHereScalePreset::Custom
			? CustomFactor
			: GetPresetFactor(Preset);
		if (SourceQuantity < 0 || !FMath::IsFinite(Factor) || Factor < 1.0
			|| Iterations < 0 || Iterations > static_cast<int32>(EUnitHereScaleLevel::Division))
		{
			return -1;
		}
		if (SourceQuantity == 0)
		{
			return 0;
		}
		if (Factor == 1.0)
		{
			return SourceQuantity <= MAX_int32 ? static_cast<int32>(SourceQuantity) : -1;
		}
		// Pure integer presets (16, 8, 4, 2, 1) use exact ceiling division, including int64 source inputs.
		if (Factor <= MAX_int32 && Factor == FMath::FloorToDouble(Factor))
		{
			const int64 Divisor = static_cast<int64>(Factor);
			int64 Result = SourceQuantity;
			for (int32 Index = 0; Index < Iterations; ++Index)
			{
				Result = Result / Divisor + (Result % Divisor != 0 ? 1 : 0);
			}
			return Result <= MAX_int32 ? static_cast<int32>(Result) : -1;
		}
		const double Divisor = FMath::Pow(Factor, static_cast<double>(Iterations));
		const double Result = FMath::CeilToDouble(static_cast<double>(SourceQuantity) / Divisor);
		return Result <= MAX_int32 ? FMath::Max(1, static_cast<int32>(Result)) : -1;
	}

	inline int32 ConvertRawQuantityToEntities(
		const int64 SourceQuantity,
		const EUnitHereScalePreset Preset,
		const EUnitHereScaleLevel ScaleLevel,
		const double CustomFactor = 0.0)
	{
		return ConvertRawQuantityToEntities(
			SourceQuantity,
			Preset,
			static_cast<int32>(ScaleLevel),
			CustomFactor);
	}
}
