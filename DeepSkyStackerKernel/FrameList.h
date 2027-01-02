#pragma once
#include "group.h"
#include "MatchingStars.h"

class CAllStackingTasks;
class CBilinearParameters;
namespace DSS
{
	class FrameList final
	{
	public:
		int index{ 0 };		// Initially zero - is the group we are currently working with

	private:
		std::vector<Group> imageGroups;
		bool batchStacking_;	// Is batch stacking in progress?

	public:
		FrameList() : batchStacking_ {false}
		{
			//
			// Add Main Group AND Group 1 (user enhancement request)
			//
			imageGroups.emplace_back(); imageGroups.emplace_back();
		}

		FrameList(const FrameList&) = delete;
		FrameList(FrameList&&) = delete;
		FrameList& operator=(const FrameList&) = delete;
		FrameList& operator=(FrameList&&) = delete;
		~FrameList() = default;

		auto groups_cbegin() const { return imageGroups.cbegin(); }
		auto groups_cend() const { return imageGroups.cend(); }

		void changePictureType(int nItem, PICTURETYPE PictureType);

		void setBatchStacking(bool v) { batchStacking_ = v; }
		bool batchStacking() { return batchStacking_; }

	private:
		template <auto Selector, bool, typename... Args>
		requires (std::invocable<decltype(Selector), ListBitMap&, bool, const Args&...>)
		void checkSelective(const bool check, const Args&... args);
		// Tells the user which files in a file list were not found, if there are any
		void reportMissingFiles(const fs::path& fileList, const QStringList& missing) const;
	public:
		void checkAbove(double threshold);

		void checkBest(double fPercent);

		void checkAll(bool value);

		void checkAllDarks(bool check);

		void checkAllFlats(bool check);

		void checkAllOffsets(bool check);

		void checkAllLights(bool check);

		void checkImage(const fs::path& image, bool check);

		//
		// Return address of the relevant ListBitMap in the current group
		//
		ListBitMap* getListBitMap(const int row);

		//
		// Remove everything from all groups, and clear the mapping from path to group number
		//
		void clear();

		inline void setGroup(int id) noexcept
		{
			index = id;
		}

		inline int lastGroupId() const noexcept
		{
			return static_cast<int>(imageGroups.size()) - 1;
		}

		inline void addGroup()
		{
			imageGroups.emplace_back();
		}

		size_t groupSize(const int id) const;

		inline size_t groupCount() const
		{
			return imageGroups.size();
		}

		fs::path getFirstCheckedLightFrame() const;

		inline QString groupName(const int id) const
		{
			return imageGroups[id].name();
		}

		size_t checkedImageCount(const PICTURETYPE type, const int id = -1) const;

		// Includes the frames that must be registered again, because plate solving
		// is now selected but they were registered without it
		size_t countUnregisteredCheckedLightFrames(const int id = -1) const;

		void fillTasks(CAllStackingTasks& tasks);

		bool isLightFrame(const fs::path& name) const;

		bool isChecked(const fs::path& name) const;

		bool getTransformation(const QString name, CBilinearParameters& transformation, VOTINGPAIRVECTOR& vVotedPairs) const;

		FrameList& saveListToFile(fs::path file);
		FrameList& loadFilesFromList(fs::path fileList);

		FrameList& beginInsertRows(const int count);
		FrameList& endInsertRows();

		bool addFile(fs::path file, PICTURETYPE PictureType = PICTURETYPE_LIGHTFRAME, bool bCheck = false, int nItem = -1);

		void blankCheckedItemScores() const;

		enum class Compatibility
		{
			Compatible,
			Mixed,			// Lights of different cameras or telescopes, each in groups of their own
			Incompatible
		};
		struct CompatibilityResult
		{
			Compatibility verdict{ Compatibility::Compatible };
			QString reason{};	// Names the files that differ, empty if Compatible
		};
		// Whether the checked images can be stacked together.  The image scale isn't looked
		// at, as it is only known after registering, see DSS::describeScaleDifferences().
		CompatibilityResult checkCompatibility() const;

		// Why the checked images can't be stacked together, taking the settings into account, or
		// empty if they can.  Images that are only registered don't need to match as much.
		QString whyIncompatible(bool registerOnly) const;

		void updateCheckedItemScores();

		void updateItemScores(const fs::path& fileName);

		QString getReferenceFrame() const;

		// Makes the light frame in this row of the current group the reference frame, or if it
		// already is, leaves no reference frame.  There is only one for all the groups.
		void toggleReferenceFrame(const int row);

		// Return true if all of the checked light frames have a Quality parameter calculated/read (> 0).
		bool isQualityAvailable() const;

		void clearOffsets();

		void clearOffset(fs::path file);

		void updateOffset(fs::path file, double xOffset, double yOffset, double angle, const CBilinearParameters& bilinearParameters, const VOTINGPAIRVECTOR& vVotedPairs);

		inline bool dirty() const
		{
			//
			// If any group is dirty we are dirty
			//
			for (auto const& g : imageGroups)
			{
				if (g.dirty()) return true;
			}
			return false;
		}

		inline FrameList& setDirty(const bool value = false) noexcept
		{
			for (auto& g : imageGroups)
			{
				g.setDirty(value);
			}
			return *this;
		}

		inline ImageListModel* currentTableModel()
		{
			return imageGroups[index].pictures.get();
		}

		inline void removeFromMap(fs::path file)
		{
			Group::removeFromMap(file);
		}

		// Change the name of the specified group
		void setGroupName(int id, const QString& name);

		//
		// retranslate group names unless changed
		//
		void retranslateUi();

	};
}
