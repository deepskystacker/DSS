#include "pch.h"
#include "Workspace.h"
#include "DSSCommon.h"
#include "zexcbase.h"
#include "ChannelCombinationSettings.h"
class WorkspaceSettings
{
public:
	WORKSPACESETTINGVECTOR				m_vSettings;

protected:
	void	CopyFrom(const WorkspaceSettings & ws)
	{
		m_vSettings = ws.m_vSettings;
	}

	void	InitToDefault(WORKSPACESETTINGVECTOR & vSettings);
	void	Init();

public:
	WorkspaceSettings()
	{
		Init();
	}
	virtual ~WorkspaceSettings() {}

	WorkspaceSettings & operator = (const WorkspaceSettings & ws)
	{
		CopyFrom(ws);
		return (*this);
	}

	WorkspaceSettings(WorkspaceSettings const& other)
	{
		CopyFrom(other);
	}

	void	InitFrom(const WorkspaceSettings & ws)
	{
		CopyFrom(ws);
	}

	WORKSPACESETTINGITERATOR	findSetting(const QString& key);
	bool	isDirty();
	void	resetDirty();
	WORKSPACESETTINGITERATOR	end()
	{
		return m_vSettings.end();
	}

	void	readSettings();
	void	saveSettings();
	void	ReadFromFile(FILE * hFile);
	void	ReadFromFile(const fs::path& fileName);
	void	SaveToFile(FILE * hFile);
	void	SaveToFile(const fs::path& fileName);
	bool	ReadFromString(const QString& theString);
	void	ResetToDefault();
};

/* ------------------------------------------------------------------- */

WorkspaceSetting & WorkspaceSetting::readSetting()
{
	QSettings settings;

	// If there wasn't a valid stored value in the settings, we will be returned 
	// a null QVariant. We for sure don't want to use that!
	QVariant variant{ settings.value(keyName) };
	QMetaType type{ Value.metaType() };
	if (!variant.isNull())
	{
		ZASSERT(variant.canConvert(type));
		variant.convert(type);
		Value = variant;
		dirty = false;
	}
	return *this;
};

/* ------------------------------------------------------------------- */

WorkspaceSetting & WorkspaceSetting::saveSetting()
{
	if (dirty)
	{
		QSettings settings;

		settings.setValue(keyName, Value);
		//dirty = false;		DO NOT RESET DIRTY BIT - that is done by resetDirty()
	}
	return *this;
};


/* ------------------------------------------------------------------- */

WorkspaceSetting & WorkspaceSetting::setValue(const WorkspaceSetting & ws)
{

	if (Value != ws.Value)
	{
		dirty = true;
		Value = ws.Value;
	};
	return *this;
};

/* ------------------------------------------------------------------- */

WorkspaceSetting & WorkspaceSetting::setValue(const QVariant& value)
{
	if (Value != value)
	{
		dirty = true;
		Value = value;
	}
	return *this;
};


/* ------------------------------------------------------------------- */
/* ------------------------------------------------------------------- */

void	WorkspaceSettings::InitToDefault(WORKSPACESETTINGVECTOR & vSettings)
{
	vSettings.clear();
	vSettings.emplace_back(WorkspaceSetting("Stacking/Light_Method", QVariant(static_cast<uint>(MBP_AVERAGE))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Light_Iteration", QVariant(static_cast<uint>(5))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Light_Kappa", QVariant(2.0)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/Debloom", QVariant(false)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/Dark_Method", QVariant(static_cast<uint>(MBP_MEDIAN))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Dark_Iteration", QVariant(static_cast<uint>(5))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Dark_Kappa", QVariant(2.0)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/Flat_Method", QVariant(static_cast<uint>(MBP_MEDIAN))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Flat_Iteration", QVariant(static_cast<uint>(5))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Flat_Kappa", QVariant(2.0)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/Offset_Method", QVariant(static_cast<uint>(MBP_MEDIAN))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Offset_Iteration", QVariant(static_cast<uint>(5))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Offset_Kappa", QVariant(2.0)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/UseWCS", QVariant(false))); 
	vSettings.emplace_back(WorkspaceSetting("Stacking/MixedImages", QVariant(false)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/BackgroundCalibration", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/PerChannelBackgroundCalibration", QVariant(true)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/BackgroundCalibrationInterpolation", QVariant(static_cast<uint>(BCI_OFFSET))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/RGBBackgroundCalibrationMethod", QVariant(static_cast<uint>(RBCM_MAXIMUM))));

	vSettings.emplace_back(WorkspaceSetting("Stacking/DarkOptimization", QVariant(false)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/UseDarkFactor", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/DarkFactor", QVariant(1.0)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/HotPixelsDetection", QVariant(true)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/BadLinesDetection", QVariant(false)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/Mosaic", QVariant(static_cast<uint>(0))));

	vSettings.emplace_back(WorkspaceSetting("Stacking/CreateIntermediates", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/SaveCalibrated", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/SaveCalibratedDebayered", QVariant(false)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/AlignmentTransformation", QVariant(static_cast<uint>(0))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/LockCorners", QVariant(true)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/PixelSizeMultiplier", QVariant(static_cast<uint>(1))));

	vSettings.emplace_back(WorkspaceSetting("Stacking/AlignChannels", QVariant(false)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/CometStackingMode", QVariant(static_cast<uint>(0))));

	vSettings.emplace_back(WorkspaceSetting("Stacking/SaveCometImages", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/ApplyFilterToCometImages", QVariant(true)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/IntermediateFileFormat", QVariant(static_cast<uint>(1))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/CompressFITS", QVariant(false)));

	vSettings.emplace_back(WorkspaceSetting("Stacking/PCS_DetectCleanHot", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/PCS_HotFilter", QVariant(static_cast<uint>(1))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/PCS_HotDetection", QVariant(static_cast<uint>(500))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/PCS_DetectCleanCold", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/PCS_ColdFilter", QVariant(static_cast<uint>(1))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/PCS_ColdDetection", QVariant(static_cast<uint>(500))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/PCS_SaveDeltaImage", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/PCS_ReplaceMethod", (static_cast<uint>(1))));

	// Channel combination (RGB / LRGB) of the stacks of several filters
	vSettings.emplace_back(WorkspaceSetting("Stacking/Channel_Enabled", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Channel_UseLuminance", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Channel_Matrix", QVariant(DSS::ChannelCombinationSettings::matrixToString(DSS::ChannelCombinationSettings::defaultMatrix()))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Channel_LuminanceFilter1", QVariant(QString("L"))));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Channel_LuminanceFilter2", QVariant(QString())));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Channel_LuminanceBlend", QVariant(1.0)));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Channel_LuminanceRed", QVariant(DSS::ChannelCombinationSettings::defaultCoefficients[0])));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Channel_LuminanceGreen", QVariant(DSS::ChannelCombinationSettings::defaultCoefficients[1])));
	vSettings.emplace_back(WorkspaceSetting("Stacking/Channel_LuminanceBlue", QVariant(DSS::ChannelCombinationSettings::defaultCoefficients[2])));

	vSettings.emplace_back(WorkspaceSetting("Register/PercentStack", QVariant(static_cast<uint>(80))));
	vSettings.emplace_back(WorkspaceSetting("Register/StackAfter", QVariant(true)));
	vSettings.emplace_back(WorkspaceSetting("Register/DetectHotPixels", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Register/PlateSolve", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("Register/DetectionThreshold", QVariant(static_cast<uint>(0))));
	vSettings.emplace_back(WorkspaceSetting("Register/UseAutoThreshold", QVariant(true)));
	vSettings.emplace_back(WorkspaceSetting("Register/ApplyMedianFilter", QVariant(false)));

	vSettings.emplace_back(WorkspaceSetting("RawDDP/Brightness", QVariant(1.0)));
	vSettings.emplace_back(WorkspaceSetting("RawDDP/RedScale", QVariant(1.0)));
	vSettings.emplace_back(WorkspaceSetting("RawDDP/BlueScale", QVariant(1.0)));
	vSettings.emplace_back(WorkspaceSetting("RawDDP/NoWB", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("RawDDP/CameraWB", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("RawDDP/BlackPointTo0", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("RawDDP/Interpolation", QVariant("Bilinear")));
	vSettings.emplace_back(WorkspaceSetting("RawDDP/SuperPixels", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("RawDDP/RawBayer", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("RawDDP/AHD", QVariant(false)));

	vSettings.emplace_back(WorkspaceSetting("FitsDDP/FITSisRAW", QVariant(false)));
	vSettings.emplace_back(WorkspaceSetting("FitsDDP/DataMin", QVariant(0.0)));
	vSettings.emplace_back(WorkspaceSetting("FitsDDP/DataMax", QVariant(1.0)));
	vSettings.emplace_back(WorkspaceSetting("FitsDDP/DSLR", QVariant("")));
	vSettings.emplace_back(WorkspaceSetting("FitsDDP/BayerPattern", QVariant(static_cast<uint>(4))));
	vSettings.emplace_back(WorkspaceSetting("FitsDDP/ForceUnsigned", QVariant(false)));

	std::sort(vSettings.begin(), vSettings.end());
};

/* ------------------------------------------------------------------- */

void	WorkspaceSettings::Init()
{
	InitToDefault(m_vSettings);		// Set up default values for all the main settings, and mark all as dirty
	//
	// Now read all the settings that have previously been saved.
	//
	// NOTE WELL:
	// When a non-null setting is read from wherever QSettings has saved it
	// that setting value in the settings cache (this workspace) will have its
	// dirty flag reset so saveSettings() won't store it again.
	//
	readSettings();		// Read all settings that were previously hardened to wherever by QSettings
	//
	// Now write out the settings whose dirty flag is still set
	// IOW those that were NOT read by readSettings().
	//
	saveSettings();						// Save all dirty settings.
};

/* ------------------------------------------------------------------- */

WORKSPACESETTINGITERATOR	WorkspaceSettings::findSetting(const QString& key)
{
	WORKSPACESETTINGITERATOR	it;
	WorkspaceSetting					s(key);

	it = lower_bound(m_vSettings.begin(), m_vSettings.end(), s);
	if (it != m_vSettings.end())
	{
		if ((*it)!=s)
			it = m_vSettings.end();
	};

	return it;
};

/* ------------------------------------------------------------------- */

bool WorkspaceSettings::isDirty()
{
	bool						bResult = false;

	for (size_t i = 0; i < m_vSettings.size() && !bResult; i++)
		bResult = m_vSettings[i].isDirty(false);

	return bResult;
};

/* ------------------------------------------------------------------- */

void	WorkspaceSettings::resetDirty()
{
	for (size_t i = 0; i < m_vSettings.size(); i++)
		m_vSettings[i].isDirty(true);
};

/* ------------------------------------------------------------------- */

void	WorkspaceSettings::readSettings()
{
	for (size_t i = 0; i < m_vSettings.size(); i++)
		m_vSettings[i].readSetting();
};

/* ------------------------------------------------------------------- */

void	WorkspaceSettings::saveSettings()
{
	for (size_t i = 0; i < m_vSettings.size(); i++)
		m_vSettings[i].saveSetting();
};

/* ------------------------------------------------------------------- */

void	WorkspaceSettings::ReadFromFile(std::FILE * hFile)
{
	// A line can be any length (the channel combination matrix is a line of JSON that grows
	// with every filter), so it is read a character at a time rather than into a buffer.
	// Reading it with fgets() would also go wrong if the file is damaged and has NUL characters
	// in it: they hide the end of the line, so the next line would be added to this one.
	// As it is, a NUL just ends the text of the line that it is in.
	std::string line;
	for (int c = std::fgetc(hFile); c != EOF; c = std::fgetc(hFile))
	{
		line += static_cast<char>(c);
		if (c == '\n')
		{
			ReadFromString(QString::fromUtf8(line.c_str()));
			line.clear();
		}
	}
	if (!line.empty())
		ReadFromString(QString::fromUtf8(line.c_str()));
};

/* ------------------------------------------------------------------- */

void	WorkspaceSettings::ReadFromFile(const fs::path& file)
{
	if (std::FILE* hFile =
#if defined(Q_OS_WIN)
		_wfopen(file.c_str(), L"rt")
#else
		std::fopen(file.c_str(), "rt")
#endif
		)
	{
		ReadFromFile(hFile);
		fclose(hFile);
	};
};

/* ------------------------------------------------------------------- */

void	WorkspaceSettings::SaveToFile(FILE * hFile)
{
	for (size_t i = 0; i < m_vSettings.size(); i++)
	{
		QVariant value = m_vSettings[i].value();

		fprintf(hFile, "#V5WS#%s#%s\n", m_vSettings[i].key().toUtf8().constData(), value.toString().toUtf8().constData());
	};
};

/* ------------------------------------------------------------------- */

void	WorkspaceSettings::SaveToFile(const fs::path& file)
{
	if (std::FILE* hFile =
#if defined(Q_OS_WIN)
		_wfopen(file.c_str(), L"wt")
#else
		std::fopen(file.c_str(), "wt")
#endif
		)
	{
		SaveToFile(hFile);
		fclose(hFile);
	};
};

/* ------------------------------------------------------------------- */

bool	WorkspaceSettings::ReadFromString(const QString& theString)
{
	bool				bResult = false;

	QString keyName, value;

	static std::map<QString, QString> keyMap {
		{ "Software\\DeepSkyStacker\\DeepSkyStacker5\\Dialogs\\Batch\\Position", "Batch/Position/" },
		{ "Software\\DeepSkyStacker\\DeepSkyStacker5\\Dialogs\\Recommended\\Position", "Recommended/Position/" },
		{ "Software\\DeepSkyStacker\\DeepSkyStacker5\\Dialogs\\StackingSteps\\Position", "StackingSteps/Position/" },
		{ "Software\\DeepSkyStacker\\EditStars", "EditStars/" },
		{ "Software\\DeepSkyStacker\\Folders", "Folders/" },
		{ "Software\\DeepSkyStacker\\FileLists", "FileLists/" },
		{ "Software\\DeepSkyStacker\\FitsDDP", "FitsDDP/" },
		{ "Software\\DeepSkyStacker\\Live", "Live/" },
		{ "Software\\DeepSkyStacker\\Output", "Output/" },
		{ "Software\\DeepSkyStacker\\DeepSkyStacker\\Position", "Position/" },
		{ "Software\\DeepSkyStacker\\RawDDP", "RawDDP/" },
		{ "Software\\DeepSkyStacker\\Register", "Register/" },
		{ "Software\\DeepSkyStacker\\SettingsFiles", "SettingsFiles/" },
		{ "Software\\DeepSkyStacker\\StarMask", "StarMask/" },
		{ "Software\\DeepSkyStacker\\Stacking", "Stacking/" },

	};

	if (theString.startsWith("#WS#"))
	{
		QString temp = theString.section("#", 2);
		QString regKey = temp.section("|", 0, 0);
		QString nameAndValue = temp.section("|", 1);
		QString name = nameAndValue.section("=", 0, 0);

		//
		// Fix issue with changed spelling of "Brightness" - DSS4 and below spelt it "Brighness"
		//
		if ("Brighness" == name)
			name = "Brightness";

		value = nameAndValue.section("=", 1);

		auto keyIter = keyMap.find(regKey);
		ZASSERT(keyMap.end() != keyIter);

		//
		// Get the root of our QSettings key name
		//
		keyName = (keyIter->second) + name;
	}
	else if (theString.startsWith("#V5WS#"))
	{
		keyName = theString.section("#", 2, 2);
		value = theString.section("#", 3).simplified();		// Remove leading and trailing white space
	}
	else
	{
		return false;
	}

	WORKSPACESETTINGITERATOR it = findSetting(keyName);
	if (it != m_vSettings.end())
	{
		//
		// Special Case for Stacking/Mosaic - don't allow Custom mode
		// 
		if ("Stacking/Mosaic" == keyName && "2" == value)
		{
			value.setNum(static_cast<int>(SM_INTERSECTION)); // Force Intersection mode
		}
		//
		// In all cases when we enter here the variable "value" will be
		// a QString.
		// We need to convert it to the same type as is currently stored
		//
		QVariant variant(value);
		QMetaType type = it->value().metaType();
		ZASSERT(variant.canConvert(type));
		variant.convert(type);
		it->setValue(variant);
		bResult = true;
	}

	return bResult;
};

/* ------------------------------------------------------------------- */

void	WorkspaceSettings::ResetToDefault()
{
	WORKSPACESETTINGVECTOR		vDefaults;

	InitToDefault(vDefaults);

	if (vDefaults.size() == m_vSettings.size())
	{
		for (size_t i = 0; i < m_vSettings.size(); i++)
			m_vSettings[i].setValue(vDefaults[i]);
	};
};


namespace {
	std::deque<WorkspaceSettings> g_WSStack;
}


Workspace::Workspace()
{
	static std::shared_ptr<WorkspaceSettings> Settings = std::make_shared<WorkspaceSettings>();
	// Settings is guaranteed to be initialised here, and this initialisation is thread-safe (static variable in funcion scope).
	this->pSettings = Settings;
}


void Workspace::setValue(const QString& key, const QVariant& value)
{
	WORKSPACESETTINGITERATOR				it;

	it = pSettings->findSetting(key);

	if (it != pSettings->end())
		it->setValue(value);
}


QVariant Workspace::value(const QString& key, const QVariant& value) const
{
	 WORKSPACESETTINGITERATOR it = pSettings->findSetting(key);

	if (it != pSettings->end())
		return it->value();
	else
		return value;
}

/* ------------------------------------------------------------------- */

bool Workspace::isDirty()
{
	return pSettings->isDirty();
}


void Workspace::resetDirty()
{
	pSettings->resetDirty();
}


void Workspace::readSettings()
{
	pSettings->readSettings();
}


void Workspace::saveSettings()
{
	pSettings->saveSettings();
}


void Workspace::ReadFromFile(FILE * hFile)
{
	pSettings->ReadFromFile(hFile);
}

//void Workspace::ReadFromFile(LPCTSTR name)
//{
//	fs::path file(name);
//	pSettings->ReadFromFile(file);
//}

void Workspace::ReadFromFile(const fs::path& file)
{
	pSettings->ReadFromFile(file);
}


void Workspace::SaveToFile(FILE * hFile)
{
	pSettings->SaveToFile(hFile);
}

void Workspace::SaveToFile(const fs::path& file)
{
	pSettings->SaveToFile(file);
}

bool Workspace::ReadFromString(const QString& string)
{
	return pSettings->ReadFromString(string);
}

void Workspace::Push()
{
	g_WSStack.push_back(*(pSettings));
}


void Workspace::ResetToDefault()
{
	pSettings->ResetToDefault();
}


void Workspace::Pop(bool bRestore)
{
	WorkspaceSettings		ws;

	if (g_WSStack.size())
	{
		ws= *(g_WSStack.rbegin());
		g_WSStack.pop_back();
		if (bRestore)
			pSettings->InitFrom(ws);
	}
}
