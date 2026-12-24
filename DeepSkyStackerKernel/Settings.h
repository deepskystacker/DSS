#pragma once

#include "Workspace.h"


class CSetting
{
public :
	QString			m_strVariable;
	QString			m_strValue;

private :
	void	CopyFrom(const CSetting & s)
	{
		m_strVariable = s.m_strVariable;
		m_strValue	  = s.m_strValue;
	}

public :
	CSetting()
	{
	}

	CSetting(const CSetting & s)
	{
		CopyFrom(s);
	}

	CSetting & operator = (const CSetting & s)
	{
		CopyFrom(s);
		return (*this);
	}

	bool operator == (const CSetting & s) const
	{
		if (m_strVariable == s.m_strVariable)
			return (m_strValue == s.m_strValue);
		else
			return false;
	}

	bool operator < (const CSetting & s) const
	{
		if (m_strVariable < s.m_strVariable)
			return true;
		else
			return false;
	}

	bool	Read(const QString&  strLine)
	{
		bool			bResult = false;

		const auto nPos = strLine.indexOf("=");
		if (nPos >= 0)
		{
			m_strVariable = strLine.left(nPos).trimmed();
			m_strValue = strLine.right(strLine.length() - nPos - 1).trimmed();
			bResult = true;
		}
		return bResult;
	}

	bool	Read(FILE * hFile)
	{
		bool			bResult = false;
		char			szBuffer[2000];

		if (fgets(szBuffer, sizeof(szBuffer), hFile))
			bResult = Read(QString::fromUtf8(szBuffer));	// As written by Write()

		return bResult;
	}

	bool	Write(FILE * hFile)
	{
		bool		bResult = true;

		fprintf(hFile, "%s=%s\n", m_strVariable.toStdString().c_str(), m_strValue.toStdString().c_str());

		return bResult;
	}
};

typedef std::set<CSetting>			SETTINGSET;
typedef SETTINGSET::iterator		SETTINGITERATOR;
typedef SETTINGSET::const_iterator	SETTINGCONSTITERATOR;

/* ------------------------------------------------------------------- */

//
// Describes how a master calibration file was made: the files it was made from,
// and the settings that affect it.  This is saved beside the master, which is
// only used again if its description is the same as that of the master wanted.
//
class CGlobalSettings
{
protected :
	// Increase this when a change to the code means that masters made by earlier versions
	// should not be used again.  Those made before there was a version have none in their
	// description, so aren't used: some of the flats had the offset wrongly applied.
	static constexpr int masterVersion{ 1 };

	SETTINGSET m_sSettings;
	std::vector<QString> m_vFiles; // Not really files - they are files with date/times on the end, so stored as a string and not a fs::path.

protected :
	bool	ReadVariableFromWorkspace(const QString& keyName, const QString& defaultValue, const QString prefix = QString())
	{
		Workspace workspace;
		QString value(workspace.value(keyName).toString());

		if (value.isEmpty())
			value = defaultValue;

		CSetting s;

		if (!prefix.isEmpty())
			s.m_strVariable = QString("%1.%2").arg(prefix).arg(keyName);
		else
			s.m_strVariable = keyName;
		s.m_strValue = value;

		m_sSettings.insert(s);

		return true;
	}

	void	AddVariable(const QString& variable, int lValue)
	{
		CSetting		s;

		s.m_strVariable = variable;
		s.m_strValue = QString("%1").arg(lValue);

		if (m_sSettings.find(s) == m_sSettings.end())
			m_sSettings.insert(s);
	}

	void	AddVariable(const QString& variable, const QString& value)
	{
		CSetting		s;

		s.m_strVariable = variable;
		s.m_strValue    = value;

		if (m_sSettings.find(s) == m_sSettings.end())
			m_sSettings.insert(s);
	}

	//
	// Identifies a file and its contents: the name, the date and time of the picture, and when
	// the file was last changed.  The last is needed because a master that is made again can
	// have the same name and date as the one it replaced.
	//
	static QString fileStamp(const fs::path& file, const QString& dateTime)
	{
		const QString changed = QFileInfo{ QString::fromStdU16String(file.generic_u16string()) }
			.lastModified().toUTC().toString(Qt::ISODateWithMs);
		return QString("%1[%2][%3]").arg(QString::fromStdU16String(file.generic_u16string()), dateTime, changed);
	}

	void	AddFileVariable(const QString& variable, const fs::path& file)
	{
		BitmapInfo		bmpInfo;

		if (GetPictureInfo(file, bmpInfo))
		{
			AddVariable(variable, fileStamp(file, bmpInfo.m_strDateTime));
		};
	}

	void	AddRAWSettings()
	{
		ReadVariableFromWorkspace("RawDDP/Brightness", "1.0", "Raw");
		ReadVariableFromWorkspace("RawDDP/RedScale", "1.0", "Raw");
		ReadVariableFromWorkspace("RawDDP/BlueScale", "1.0", "Raw");
		ReadVariableFromWorkspace("RawDDP/NoWB", "0", "Raw");
		ReadVariableFromWorkspace("RawDDP/CameraWB", "0", "Raw");
		ReadVariableFromWorkspace("RawDDP/BlackPointTo0", "0", "Raw");
		AddBayerSettings();
	}

	// How Bayer images are turned into colour, which is the same setting for RAW and FITS files
	void	AddBayerSettings()
	{
		ReadVariableFromWorkspace("RawDDP/Interpolation", "", "Bayer");
		ReadVariableFromWorkspace("RawDDP/SuperPixels", "0", "Bayer");
		ReadVariableFromWorkspace("RawDDP/RawBayer", "0", "Bayer");
	}

	void	AddFITSSettings()
	{
		ReadVariableFromWorkspace("FitsDDP/FITSisRAW", "0", "Fits");
		ReadVariableFromWorkspace("FitsDDP/DataMin", "0", "Fits");
		ReadVariableFromWorkspace("FitsDDP/DataMax", "1", "Fits");
		ReadVariableFromWorkspace("FitsDDP/DSLR", "", "Fits");
		ReadVariableFromWorkspace("FitsDDP/BayerPattern", "4", "Fits");
		ReadVariableFromWorkspace("FitsDDP/ForceUnsigned", "0", "Fits");
		AddBayerSettings();
	}

public :
	CGlobalSettings()
	{
	}

	virtual ~CGlobalSettings()
	{
	}

	bool	ReadFromFile(const fs::path&);
	bool	InitFromCurrent(CTaskInfo * pTask, const fs::path&);
	void	WriteToFile(const fs::path&);

	virtual void	ReadFromRegistry() {}

	bool operator == (const CGlobalSettings & gs) const;
};

/* ------------------------------------------------------------------- */

class CDarkSettings : public CGlobalSettings
{
public :
	CDarkSettings() {}
	virtual ~CDarkSettings() override {}

	virtual void	ReadFromRegistry() override
	{
		ReadVariableFromWorkspace("Stacking/Dark_Method", "0");
		ReadVariableFromWorkspace("Stacking/Dark_Iteration", "5");
		ReadVariableFromWorkspace("Stacking/Dark_Kappa", "2.0");
	}

	void	SetMasterOffset(CTaskInfo * pTask)
	{
		if (pTask && !pTask->m_strOutputFile.empty())
			AddFileVariable("MasterOffset", pTask->m_strOutputFile);
	}
};

/* ------------------------------------------------------------------- */

class CFlatSettings : public CGlobalSettings
{
public :
	CFlatSettings() {}
	virtual ~CFlatSettings() override {}

	virtual void	ReadFromRegistry() override
	{
		ReadVariableFromWorkspace("Stacking/Flat_Method", "0");
		ReadVariableFromWorkspace("Stacking/Flat_Iteration", "5");
		ReadVariableFromWorkspace("Stacking/Flat_Kappa", "2.0");
	}

	void	SetMasterOffset(CTaskInfo * pTask)
	{
		if (pTask && !pTask->m_strOutputFile.empty())
			AddFileVariable("MasterOffset", pTask->m_strOutputFile);
	}
	void	SetMasterDarkFlat(CTaskInfo * pTask)
	{
		if (pTask && !pTask->m_strOutputFile.empty())
			AddFileVariable("MasterDarkFlat", pTask->m_strOutputFile);
	}
};

/* ------------------------------------------------------------------- */

class COffsetSettings : public CGlobalSettings
{
public :
	COffsetSettings() {}
	virtual ~COffsetSettings() override {}

	virtual void	ReadFromRegistry() override
	{
		ReadVariableFromWorkspace("Stacking/Offset_Method", "0");
		ReadVariableFromWorkspace("Stacking/Offset_Iteration", "5");
		ReadVariableFromWorkspace("Stacking/Offset_Kappa", "2.0");
	}
};

/* ------------------------------------------------------------------- */


