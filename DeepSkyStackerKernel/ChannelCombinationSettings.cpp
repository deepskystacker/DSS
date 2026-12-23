#include "pch.h"
#include "ChannelCombinationSettings.h"
#include "Workspace.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace DSS
{
	namespace
	{
		constexpr auto EnabledKey = "Stacking/Channel_Enabled";
		constexpr auto UseLuminanceKey = "Stacking/Channel_UseLuminance";
		constexpr auto MatrixKey = "Stacking/Channel_Matrix";
		constexpr auto LuminanceFilter1Key = "Stacking/Channel_LuminanceFilter1";
		constexpr auto LuminanceFilter2Key = "Stacking/Channel_LuminanceFilter2";
		constexpr auto BlendKey = "Stacking/Channel_LuminanceBlend";
		constexpr std::array<const char*, 3> CoefficientKeys{
			"Stacking/Channel_LuminanceRed", "Stacking/Channel_LuminanceGreen", "Stacking/Channel_LuminanceBlue" };
	}

	std::vector<FilterMapping> ChannelCombinationSettings::defaultMatrix()
	{
		return {
			{ QStringLiteral("R"), 1.0, 0.0, 0.0 },
			{ QStringLiteral("Ha"), 1.0, 0.0, 0.0 },
			{ QStringLiteral("SII"), 1.5, 0.0, 0.0 },
			{ QStringLiteral("G"), 0.0, 1.0, 0.0 },
			{ QStringLiteral("B"), 0.0, 0.0, 1.0 },
			{ QStringLiteral("OIII"), 0.0, 0.0, 1.0 }
		};
	}

	bool ChannelCombinationSettings::sameFilter(const QString& a, const QString& b)
	{
		return 0 == a.simplified().compare(b.simplified(), Qt::CaseInsensitive);
	}

	QString ChannelCombinationSettings::matrixToString(const std::vector<FilterMapping>& matrix)
	{
		QJsonArray rows;
		for (const auto& row : matrix)
			rows.append(QJsonObject{ { "f", row.filterName.simplified() }, { "r", row.red }, { "g", row.green }, { "b", row.blue } });
		return QString::fromUtf8(QJsonDocument{ rows }.toJson(QJsonDocument::Compact));
	}

	std::vector<FilterMapping> ChannelCombinationSettings::matrixFromString(const QString& string)
	{
		std::vector<FilterMapping> result;
		const auto document = QJsonDocument::fromJson(string.toUtf8());
		for (const auto& value : document.array())
		{
			const auto row = value.toObject();
			result.push_back({ row["f"].toString().simplified(), row["r"].toDouble(), row["g"].toDouble(), row["b"].toDouble() });
		}
		return result;
	}

	void ChannelCombinationSettings::clamp() noexcept
	{
		for (size_t channel = 0; channel < luminanceCoefficients.size(); ++channel)
			luminanceCoefficients[channel] = std::clamp(luminanceCoefficients[channel], minimumCoefficient(channel), maximumCoefficient(channel));
		luminanceBlend = std::clamp(luminanceBlend, 0.0, 1.0);
	}

	ChannelCombinationSettings ChannelCombinationSettings::load()
	{
		const Workspace workspace;
		ChannelCombinationSettings settings;

		settings.enabled = workspace.value(EnabledKey, false).toBool();
		settings.useLuminance = workspace.value(UseLuminanceKey, false).toBool();
		// An empty string is a valid (if useless) matrix, so a missing key is the only way to get the default.
		settings.matrix = matrixFromString(workspace.value(MatrixKey, matrixToString(defaultMatrix())).toString());
		settings.luminanceFilter[0] = workspace.value(LuminanceFilter1Key, settings.luminanceFilter[0]).toString().simplified();
		settings.luminanceFilter[1] = workspace.value(LuminanceFilter2Key, QString{}).toString().simplified();
		settings.luminanceBlend = workspace.value(BlendKey, 1.0).toDouble();
		for (size_t channel = 0; channel < CoefficientKeys.size(); ++channel)
			settings.luminanceCoefficients[channel] = workspace.value(CoefficientKeys[channel], defaultCoefficients[channel]).toDouble();
		settings.clamp();
		return settings;
	}

	void ChannelCombinationSettings::save() const
	{
		Workspace workspace;

		workspace.setValue(EnabledKey, enabled);
		workspace.setValue(UseLuminanceKey, useLuminance);
		workspace.setValue(MatrixKey, matrixToString(matrix));
		workspace.setValue(LuminanceFilter1Key, luminanceFilter[0].simplified());
		workspace.setValue(LuminanceFilter2Key, luminanceFilter[1].simplified());
		workspace.setValue(BlendKey, luminanceBlend);
		for (size_t channel = 0; channel < CoefficientKeys.size(); ++channel)
			workspace.setValue(CoefficientKeys[channel], luminanceCoefficients[channel]);
	}

	bool ChannelCombinationSettings::isLuminance(const QString& filter) const
	{
		if (!useLuminance)
			return false;
		if (filter.simplified().isEmpty())
			return true;
		return std::ranges::any_of(luminanceFilter, [&](const QString& name) { return !name.simplified().isEmpty() && sameFilter(name, filter); });
	}

	const FilterMapping* ChannelCombinationSettings::mappingFor(const QString& filter) const
	{
		const auto it = std::ranges::find_if(matrix, [&](const FilterMapping& row) { return sameFilter(row.filterName, filter); });
		return it == matrix.end() ? nullptr : std::addressof(*it);
	}

	QStringList ChannelCombinationSettings::luminanceFiltersInMatrix() const
	{
		QStringList result;
		if (!useLuminance)
			return result;
		for (const QString& name : luminanceFilter)
			if (const auto* const mapping = mappingFor(name); !name.simplified().isEmpty() && mapping != nullptr
				&& (mapping->red != 0.0 || mapping->green != 0.0 || mapping->blue != 0.0))
				result << name.simplified();
		return result;
	}

	bool ChannelCombinationSettings::isUsed(const QString& filter) const
	{
		if (isLuminance(filter))
			return true;
		const auto* const mapping = mappingFor(filter);
		return mapping != nullptr && (mapping->red != 0.0 || mapping->green != 0.0 || mapping->blue != 0.0);
	}
}
