Welcome to DeepSkyStacker 6.3.3 Beta 1
======================================

Reporting problems:

Please report problems with DeepSkyStacker to the DeepSkyStacker mailing list hosted at groups.io:
<https://groups.io/g/DeepSkyStacker>
Thank you.

Known problems:

1. When the image exposure is less than 1ms and double-click to edit is used, if the user clicks away from the editor, 
   then the exposure is set to zero.   This would be a lot of work to fix as it would require us to implement our own
   custom edit control for the table cell.
   This is considered a LOW priority issue - if anyone wants to develop code to do this a pull request will be considered.

Changes for DeepSkyStacker 6.3.3 Beta 1
=======================================

1.  Light frames taken with different cameras and/or telescopes can now be stacked together.   Turn on "Stack images
    from different cameras or telescopes" on the Light tab of the Stacking Settings (it is off by default).   The
    light frames are aligned by plate-solving instead of by matching stars, lens distortion is corrected, and they are
    all resampled to the scale of the reference frame.
    - Put the images of each camera and telescope, with their calibration frames, in a group of their own.   There
      must be no checked images in the Main Group.
    - Plate-solving is turned on with this setting, and every light frame must have been plate-solved.   Light frames
      that were registered by an earlier release must be registered again.
    - If you don't choose a reference frame, the best light frame of the camera and telescope with the finest image
      scale is used.   The percentage of frames to stack applies to each camera and telescope separately.
    - Bayer Drizzle is replaced by bilinear interpolation for these stacks.
    - Monochrome and colour light frames can be stacked together.   The monochrome ones are used as luminance, so they
      reduce the noise and add detail without diluting the colours.   They must have been taken without a filter or
      with a luminance filter.
    - Mosaic mode can be used.   The result is as large as necessary to contain all the light frames, in the image
      scale of the reference frame, so there is a question first if it would be very large.
    - Channel Combination can be used, also if the light frames of one filter are from different cameras or telescopes.
    - The Entropy Weighted Average and comet stacking can't be used.   A message is displayed in each case.
    - The brightness of the images from each camera and telescope is matched automatically, using the stars that they
      have in common.   There is a warning if there are too few of these.
    - If background calibration is enabled it always uses the Offset method, whatever is selected in the settings, as
      the Linear and Rational methods would undo the matching of the brightness.
    - If you change the white balance, brightness or colour scales in the RAW/FITS settings, the light frames must be
      registered again.
    - The window that is displayed before stacking lists the image size, image scale, number of light frames and total
      exposure for each camera and telescope.
    - The help has a new section, "Images from different Cameras and Telescopes", on the Technical Details page.

2.  The image list has a new Scale column, which displays the image scale in arc seconds per pixel of light frames that
    have been plate-solved.   There is a warning before stacking if the scales differ by more than 1%, unless this is
    expected because of the new setting or because the frames are for different filters of a Channel Combination.

3.  The check that the checked images can be used together has been improved:
    - The message now names the files and groups that don't match.
    - Images that don't match are now found in every group.   Previously a mismatch in one group could be missed if
      there was another group after it.
    - Batch stacking and DeepSkyStackerCL now make this check too, so file lists with images that don't match are now
      reported as an error.
    - Images from different cameras can be registered together if they are in different groups.

4.  The Average and Auto Adaptive Weighted Average methods now ignore light frames that don't cover a pixel, in all
    stacks, and so does DeepSkyStackerLive.   Previously these counted as black, so the parts of the image that only
    some of the light frames cover, such as the edges of a dithered stack, were too dark.   Now they are as bright as
    the rest of the image, but they have more noise as fewer light frames are used there.   The rest of the image
    isn't affected.

5.  Bug fix: With the Kappa-Sigma Clipping and Median Kappa-Sigma Clipping methods, the last columns at the right-hand
    edge of the image (up to 15) were not clipped properly if its width was not a multiple of 16, so satellite trails
    and hot pixels could remain there.

6.  Bug fix: Kappa-Sigma Clipping could occasionally produce black pixels when stacking images with floating point
    pixels.

7.  Bug fix: Light frames could be calibrated with calibration frames of a different image size.   This is no longer
    possible.

8.  Bug fix: If there were calibration frames of several groups in the same folder, the master file of one group could
    overwrite that of another, and was then used for both.   Now the group number is added to the file name if that
    would happen.   Existing master files can still be used.

9.  Bug fix: If only some of the groups had offset/bias frames, the wrong black point could be used for the RAW files of
    the other groups.

10. Bug fix: DeepSkyStacker and DeepSkyStackerCL crashed when loading a file list in which a group number was missing,
    such as one with files in groups 1 and 3 but none in group 2.   DeepSkyStacker saves such a list if a group is
    empty.

11. Bug fix: In batch stacking, after a file list with several groups the Main Group files of the next list could be put
    in another group.

12. Bug fix: On macOS and Linux, files could be reported as missing when loading a file list that was saved in a folder
    reached through a symbolic link.

Changes for DeepSkyStacker 6.3.2
================================

1.  When using plate-solving, only write the information about the 100 brightest stars into the info.txt files.

2.  Add Channel Combination, which stacks the light frames taken through each filter separately, and then combines the
    stacks into one colour image (RGB, or LRGB if luminance frames are used).   It is turned on in the new "Channel
    Combination" tab of the Stacking Settings, where a table sets how much each filter contributes to the red, green
    and blue channels, so narrowband filters such as Ha, SII and OIII can be used as well.
    - The filter is taken from the FITS file header, so this is intended for FITS files.   Light frames with no
      filter name are treated as luminance if "Use luminance frames" is checked.
    - If "Use luminance frames" is checked, but none of the light frames being stacked is a luminance frame (that is,
      none has the name of a luminance filter or no filter name), a synthetic luminance image is built and used
      instead.   It is a weighted average of the stacks of all the filters that contribute to the red, green or blue
      channel, after scaling them to the same brightness, and the stacks with less noise are given more weight.   It
      is used in the same way as real luminance, so the "Luminance blend" setting applies to it.   It is saved with
      the stacks for the filters, with "_SyntheticL" added to the file name, and the recap that is displayed before
      stacking says when it will be built.   If there are any luminance frames, only those are used for the luminance.
      To combine the colours without any luminance, uncheck "Use luminance frames".
    - Flat frames are matched to the light frames taken through the same filter.   Dark flats are used for the flats
      of every filter.
    - Frames with different binning (e.g. 1x1 luminance and 2x2 colour) can be used together.
    - All the light frames must be plate-solved when they are registered, as that is how the filters are aligned.
      Plate-solving is turned on when Channel Combination is enabled.
    - The stack for each filter is saved as well as the combined image.
    - It can't be used with comet stacking, or with images that are already in colour, although Bayer (CFA) images
      can be used.

3.  Bug fix: Stacking with Bayer Drizzle gave wrong results when 2x or 3x drizzle was used, or when the stacking mode
    was Intersection or Mosaic.   The adjustment for the coverage of each colour ignored the drizzle factor, which gave
    a strong repeating pattern in the image, and used the size of the output image rather than that of the light
    frame, so pixels close to the right-hand and bottom edges could be too bright or too dark.   The offsets of the
    Bayer pattern (XBAYROFF and YBAYROFF in FITS files) were ignored as well.   The code was changed to calculate the
    coverage in exactly the same way as the light frames are stacked.   Images stacked with 1x Bayer Drizzle in
    Standard mode are not affected, unless the FITS files specify a Bayer pattern offset.

    Note that 2x and 3x Bayer Drizzle need plenty of dithered light frames.   With only a few, some pixels will have no
    red or blue data at all.

4.  Bug fix: Existing master calibration files were never used again, so they were re-created each time.   Masters
    created by earlier releases will be re-created once.   A master flat is now re-created if its dark flat has changed.

5.  Bug fix: More than one reference frame could be chosen if they were in different groups, although only one was used.
    Now there can only be one.   A reference frame that has not been registered yet is now marked in the list, and is
    no longer forgotten when a file list is loaded.

6.  Files in a file list that can't be found are now reported.   Previously they were ignored without any message.

7.  Batch stacking changes:
    - If a file list fails, the remaining file lists are still processed, and the failures are reported in one message
      at the end.   Previously the lists after the one that failed were not processed.
    - The batch no longer stops to wait for an answer to a question.   The answer is taken to be No, so that file list
      fails and the question is included in the message at the end.
    - Light frames that could not be registered or aligned are reported.
    - A file list that was cancelled stays checked.

8.  DeepSkyStackerCL changes:
    - Bug fix: The reference frame chosen in the file list was not used for stacking.
    - Bug fix: If /s was used without /r, light frames that had not been registered were left out of the stack.   Now
      they are registered first.
    - It now returns an exit code: 0 if it worked, 1 if registering, stacking or saving the result failed, and 2 if the
      command line was wrong.   Previously it always returned 0, so scripts that check the exit code may be affected.
    - Warnings, and the names of light frames that could not be stacked, are written to the error output.

9.  Bug fix: Numbers and dates were still displayed in the format of the system locale after a different language was
    chosen in the About dialogue.

10. Bug fix: DeepSkyStackerLive accepted thresholds with a decimal comma (e.g. "7,5" in German) but saved them as zero.

11. Bug fix: Some French, German, Dutch and Spanish translations displayed the wrong values in the stacking steps, and
    the Czech translation used the same name for flats and dark flats.   Translate the text for the offset frames used
    with flats, which had not been translated in any language.

12. macOS 14.4 or later is now required, as that is the oldest version that Qt 6.12.1 supports.   The installer displays
    an error message and stops if the version of macOS is older than that.

13. Bug fix: The "Black Point" slider on the ASinH stretch tab only went up to 0.02, although values of up to 0.2 could
    be typed in the box beside it.   It now covers the whole range.

14. Mosaic stacking no longer needs a reference frame that overlaps all the other frames.

    Why it was changed: Without plate-solving, every light frame was aligned by matching its stars with those of the
    reference frame.   If the reference frame, whether chosen by you or automatically, was at the edge of the mosaic,
    the frames on the far side had too few stars in common with it, or none, and were left out of the stack.   So it
    only worked well with a reference frame in the centre.

    Why the new code is better:
    - Frames that can't be matched with the reference frame are now aligned using the frames between them and the
      reference frame, step by step until the whole mosaic is covered.   So any frame can be the reference frame, as
      long as there is a chain of overlapping frames from it to all the others.   In a test with a real mosaic of 36
      frames (four corner panels and a central one) and a reference frame in a corner, only 18 frames could be
      aligned before, and now all 36 are.
    - Frames that have only a partial overlap with the reference frame are aligned more accurately.   Previously only
      the stars in that overlap were used, so the opposite side of the frame could be several pixels out.   Now the
      stars in the overlaps with all the neighbouring frames are used, which avoids blurred or doubled stars there.
    - If plate-solving is used but some of the frames could not be solved, the solved frames are placed by their plate
      solutions, and the others are aligned to them by their stars.   For this the reference frame must be solved.
      Previously, if any frame was not solved, none of the plate solutions were used.
    - Frames placed by their plate solutions are positioned more accurately if they are far from the reference frame.

15. Bug fix: Frames with few stars and a small overlap could be rejected although they had been matched correctly.   The
    check for false matches, added in 6.3.0, required a number of matching stars that such frames can't reach, so a
    panel of a mosaic could be left out even if the reference frame was in the centre.   Fewer matching stars are now
    accepted, but only if the frame is not distorted by the alignment and a good part of the stars in the overlap match.

16. Bug fix: There were thin dark or coloured lines along the edges of the light frames where only a few frames overlap,
    mostly in mosaics.   Entropy Weighted Average gave the wrong brightness to pixels that a frame only partly covers,
    the other methods except Average and Maximum now ignore such pixels.   Also, the bilinear interpolation of Bayer
    images gave the wrong colours to the outermost pixels of each frame.

17. Mosaics: if background calibration is on, the sky background of the light frames is now matched where they overlap.
    Making the medians of the frames the same, as is done for other images, left visible steps between the panels if
    some of them contained more nebulosity than others.   The light frames are read twice for this, so it takes longer.

18. Improvements to the ASinH stretch:
    - The Autostretch button now gives much better results.   The sky background is put at 12.5% of full brightness, as
      the MTF Autostretch does, and parts of the image that no light frame covers are ignored.   Previously the result
      depended on how much of the image the objects filled, so images with only small objects, and images with a large
      nebula, were stretched wrongly.
    - Add a "White Point" control, which Autostretch also sets.   Reducing it gives more contrast to the fainter parts
      of the image, such as the arms of a galaxy.   The brightest parts, such as its core, are compressed so that they
      keep their detail.
    - Add a "Neutral sky background" option, which is on by default.   It gives the sky background the same level in
      the red, green and blue channels, which removes the colour cast caused by light pollution or the camera.   Turn
      it off if a nebula fills the whole image, as the nebula would lose its colour.
    - The stretch factor can now be up to 10000 (was 2000), and the black point up to 0.5 (was 0.2).   The slider for
      the stretch factor is now logarithmic.
    - Bug fix: The part of the stretch that is meant to keep the colour of very bright areas never had any effect.

19. The help is now available in Dutch, and is displayed if the language is set to Dutch.

20. Bug fix: DeepSkyStackerLive could not display the help, as it looked for the help file in the wrong folder, and the
    names of some of the help files for other languages were wrong as well.   The help now opens at the section about
    DeepSkyStacker Live.

21. Correct about 100 labels and messages in the Dutch translation that were wrong or misspelt.   For example, "Median"
    was translated as "Rechtlijnig", which means rectilinear, and is now "Mediaan".

22. Add a "Preserve colour" slider to the MTF stretch tab.   The MTF stretch made the colours of anything bright, such
    as stars and the cores of galaxies, fade towards white.   The slider sets how much of that to prevent: at 0% the
    result is the same as before, and at 100% as much of the colour as possible is kept.   The default is 60%, so
    images will look more colourful than before.   Higher values also make colour noise in the sky more visible.

23. Add a "Gradient Removal" tab to the processing panel.   It measures the sky background, and subtracts the gradient
    caused by light pollution or moonlight.
    - It must be used before the image is stretched, so it is the tab that is selected when an image is opened.   The
      image is displayed with a strong stretch while the tab is selected, so that the gradient can be seen.   This
      doesn't change the image itself.
    - Nebulae and galaxies must not be mistaken for sky.   DeepSkyStacker looks for them and marks those it finds with
      boxes, which can be moved, resized or removed, and more can be added by dragging on the image.
    - "Complexity of the gradient" sets how complicated a gradient can be followed.   It should be as low as possible,
      as higher values may also remove faint nebulosity.
    - Click on "Remove gradient" to see the result, and then use Apply to keep it.
    - Don't use it if nebulosity fills the whole image, as that can't be distinguished from a gradient.

24. Add a "Photometric Colour" tab to the processing panel.   It measures the stars in the image, compares them with
    their known colours in the Gaia star catalogue, and corrects the colours of the image.   A star like the Sun
    becomes white, and the sky background neutral.
    - It is best used after removing any gradient, and before stretching the image.   It can also be used after
      stretching, but then the result is only approximate.   That isn't possible if the image had already been
      stretched when it was opened.
    - Click on "Calculate" to see the result, and then use Apply to keep it.   The tab shows how many stars were used,
      and how closely their colours match the expected ones.
    - The image is plate-solved to identify its stars.   If the files needed for that, or the file of star colours
      (58 MB), are not installed, DeepSkyStacker asks whether to download them.
    - Don't use it for images taken with narrowband filters, as they don't have natural colours.
    - The star colours come from the Gaia mission of the European Space Agency.   Credit: ESA/Gaia/DPAC.   The licence
      of this data (CC BY-NC 3.0 IGO) doesn't allow commercial use.

25. The MTF Autostretch now keeps the colours right when the sliders are not linked.   Previously each channel was
    stretched by a different amount, so the colours of stars and galaxies depended on any gradient in the sky.   Now
    only the black points differ, which makes the sky background neutral, and all the channels are stretched by the
    same amount.

26. Changes to saving the final image:
    - Bug fix: The image could be saved without a ".tif" or ".fits" extension if there was a '.' in the file name, or
      with the wrong one if the file type was changed.   The extension now always matches the file type, so "M31.x5"
      is saved as "M31.x5.tif" or "M31.x5.fits".   The extensions ".tiff", ".fit" and ".fts" can still be used.
    - The Compression options are now only displayed for TIFF files.   Compression of FITS files is controlled by the
      "Intermediate Files" tab of the Stacking Settings.

27. Changes to saving a star mask:
    - Bug fix: The file could be saved with an extension that didn't match the file type, for example a TIFF file with
      the name "mask.fits".   The extension is now corrected if necessary.
    - Bug fix: If the file dialogue was cancelled, DeepSkyStacker still tried to create the star mask, but without a
      file name.   Now it returns to the star mask dialogue.

28. Bug fix: When light frames were registered without plate-solving, the quality was always 0.01.   Because of this,
    stacking only the best frames, and the automatic choice of the reference frame, didn't work properly.   This was
    wrong in 6.3.0, and in the withdrawn 6.3.1 release.   Light frames that were registered
    without plate-solving by those versions must be registered again, as the wrong value is saved in their .info.txt
    files.

29. Bug fix: When plate-solving was enabled, the WCS data in the header of a FITS file was used to align a light frame if
    there was no plate solution for it, without saying so.   That happened if the frame could not be solved, or if it
    had been registered before plate-solving was enabled.   Some applications write WCS data left over from another
    image, so such frames could be badly aligned.
    - The WCS data in the file is now only used to align frames if plate-solving is turned off.   When plate-solving,
      it is still used as a hint of where to look first.
    - Light frames that were registered without plate-solving are now registered again automatically, the next time
      they are registered or stacked with plate-solving enabled.   Any changes made to the stars of those frames are
      lost.   Previously "Register already registered pictures" had to be checked.
    - Frames that could not be solved are not tried again each time, unless "Register already registered pictures" is
      checked.

30. Plate-solving and the use of WCS data from FITS files are now separate settings:
    - When plate-solving is enabled, the light frames are always aligned using the solutions found by DeepSkyStacker.
      Previously that also needed "Use WCS Data" to be checked in the stacking settings.
    - That setting is now called "Use WCS data from FITS files", and only applies when plate-solving is turned off.
      Enabling plate-solving or channel combination no longer turns it on.   It may still be on because an earlier
      version did that, so uncheck it if the WCS data in your files isn't reliable.
    - If a light frame can't be plate-solved, its stars are now found by star detection, using the detection threshold
      and median filter settings.   Previously it had no stars, so it was never stacked.   If any light frame isn't
      solved, all of them are aligned by matching their stars, except in a mosaic (see item 14).   Channel combination
      still needs all the frames to be solved.

31. Bug fix: The new progress dialogue always displayed "1 Processor Used".   It now displays the number of processors
    that DeepSkyStacker is allowed to use, or the number in use while detecting stars or aligning by plate solutions,
    as those use fewer.   On Linux and macOS, the maximum number of processors set in the Stacking
    Settings was ignored while registering and stacking, and all of them were used.

Changes for DeepSkyStacker 6.3.0
================================

1.  Bug fix: MasterDark and MasterDarkFlat files were written without the TIFF EXIF Exposure tag, and the code that
    constructed the filenames had a few problems.   The code has now been re-written so that:

    If the exposure time is >= 0.1 second, MasterDark and MasterDarkFlat files are now written with a file name that
    includes the exposure with varying decimal digits of precision:
        >= 0.1s: two digits (e.g.: MasterDarkFlat_ISO800_0.25s.tif)
        >= 1s:   one digit (e.g.: MasterDarkFlat_ISO800_6.5s.tif)
        >= 10s:  zero digits (e.g.: MasterDarkFlat_ISO800_10s.tif)

    If the exposure is < 0.1 second, then the file name is written as fractions of a second with the '/' replaced
    by '-' with no decimal digits for the divisor (e.g. MasterDarkFlat_ISO800_1-15s.tif).

2.  Bug fix: Crash attempting to use either the MTF or ASinH stretch when processing a monochrome image.

3.  Bug fix: If a file list file in the Most Recently Used list of file lists is on a drive that isn't "ready", a
    std::filesystem::filesystem_error exception was thrown when checking the file status.  This terminated DeepSkyStacker.
    The code was changed to avoid raising an exception.    Inaccessible file list entries will be removed from the MRU list.

4.  If a floating point FITS file is being read and the data values read are outside the range [DATAMIN, DATAMAX] 
    specified in the FITS header or defaulted from the FITS/DDP settings, issue a warning reporting the data range in
    use and the actual out of range pixel values and stop processing the file.

5.  Bug fix: Correction to handling of data in FITS files with signed integer data.   For example, when reading a FITS
    file with two byte signed integer data, the values need to be adjusted from a range of [-32768, 32767] to a range
    of [0, 65535] prior to scaling to the range used internally by DeepSkyStacker of [0.0, 255.0]

6.  Change the default for the use of WCS data in FITS light frames to false.  This was done as some applications use
    stale WCS data from the last frame that they plate solved, which is no good for accurate image alignment.

7.  Bug fix: Claude Code assisted fixes to the WCS code as it was neither complete, nor correct.

8.  Update boost to 1.92.0, cfitsio to 4.7.0, exiv2 to 0.28.9, expat to 2.9.0, freeglut to 3.8.0, libraw to 0.22.3,
    tiff to 4.7.2, and zlib to 1.3.2.

9.  Change the code in FITSUtil.cpp to allow ADU values that are slightly smaller than DATAMIN, or slightly larger than
    DATAMAX when reading FITS files containing floating point data.  This is necessary because the quantization of the
    data by RICE compression can result in values that are slightly outside the range [DATAMIN, DATAMAX].

10. Update Qt to 6.12.1 for all platforms

11. Change the code in DeepSkyStackerLive to use qwt for the graphs, rather than QtCharts which is now deprecated.  QtGraphs
    was not an option because it uses the GPL license.

12. Test version of an enhancement to allow flats, dark-flats, and the related bias frames to be shot with a different
    ISO or Gain value from the lights, darks, and related bias frames.   This was reported by Ray Butler in the following
    mailing list post: <https://groups.io/g/DeepSkyStacker/message/34084>.

13. Increase the acceptable epsilon value for DATAMIN and DATAMAX to 1.0e-3 from 1.0e-4.

14. Report frame offset (dX, dY) as the shift of the image centre rather than the shift of pixel (0,0)
    For small image rotations the results are similar, but with large rotations, the rotation moves pixel (0,0) by hundreds
    of pixels.  That lever arm swamps the real translation.  Reporting the shift of the centre pixel aligns with other
    software such as Maxim DL.
	
15. Add support for plate-solving all images for registration and stacking using a C++ port of skyshot-solver.

16: Write the final output image with plate-solved WCS information if writing as a FITS file.

17. Stop star registration hanging on star-less (noise only) images.  On an image containing only noise the auto-threshold
    search descended to 0.05%, which could be below the noise level. A large fraction of all pixels then became star
    candidates, making registration extremely slow and producing many false stars that made Compute Offsets appear to hang.

	- Estimate the image's noise sigma (MAD of adjacent-pixel differences) and
  	  never let the auto-threshold go below max(0.05%, 3 sigma).
	- Limit the threshold search to 30 iterations as a safety net.

    Co-Authored-By: Claude Sonnet 5.5

18. Reject star alignments that too few distinct stars agree with.  With a reference frame containing only noise "stars",
    triangle matching could accept a false alignment, which was then stacked with no warnings.

19. Bug fix: Incorrect star matching resulting in the wrong candidate pairs being rejected.

20. Major code re-factoring so that long running code is no longer run on the UI thread.
    The old progress dialogue is replaced with a completely new design that that actually runs that work in its own
    thread pool and makes use of QPromise::setProgressRange() and QPromise::setProgressValue() to update the progress
    bars.  This is something I've wanted to do for ages.
    Claude Sonnet 5.5 was able to do a lot of the hard work for me with a fair amount of guidance.

21. Add an Autostretch button to the AsinH stretch tab that automatically determines the black point and beta values
    for the stretch.   The black point is set to 2.5 sigma below the median (or background) level.

22. Add a line to the info.txt files when registering camera raw files reporting the White Balance setting that
    DeepSkyStacker is using (None, Daylight or Camera)

Changes for DeepSkyStacker 6.2.2
================================

1.  Bug fix: When light frames with extremely short exposures were registered, the star intensity values in the ".info.txt"
    files were written as 0.00 which meant that they were not treated as valid when read back in.   The code has been
    changed to write this information with 6 decimal places rather than 2.  While technically this was a bug, it would
    only ever cause a problem with what would normally be considered as very under-exposed light frames.

2.  Decrease the sensitivity of arrow keys and page-up/page-down keys for the MTF sliders and spin boxes by a factor of
    one hundred.   Set the spin boxes to be accelerated, so the spin box will increase/decrease the value faster the
    longer you hold the button/key down.   Turn off keyboard tracking for the spin boxes so the values are only read
    when the entry field loses focus.

3.  Improve mouse wheel handling for MTF slider controls so that the slider movement is proportional to the amount
    the mouse wheel is rotated.

4.  Change the MTF sliders so that the scale is non-linear by using the square root of the value to set the position of
    the sliders.   This expands the scale at the lower end.

5.  Bug fix: The Histogram was not always updated when Apply was pressed.

6.  Reduce limit for star detection to 0.00050 (was 0.000750).  This means that more very faint stars can be found
    in images with very short exposures.

7.  If the ROWORDER keyword in a FITS file header specifies BOTTOM-UP, invert the image as it is being read.
    Write FITS files with the ROWORDER keyword set to TOP-DOWN.

8.  Implement a Saturation tab for the processing pane.   It provides controls to adjust both saturation and
    vibrance.  The vibrance control lets you selectively boost the intensity of muted, less saturated colours.
    You would typically use this after Applying an MTF stretch, as that tends to desaturate colours in the image.

9.  Fix some problems with the handling of the Apply buttons of the Processing tabs.

10. Remove the percent symbol from the sky background column data in the image list display and add it to the column
    header.

11. Re-write the saturation and vibrance code to improve the performance by using SSE2.

12. Change the MTF sliders so that the mid-tone slider is drawn with the triangle at the top, and change the hit-test
    code to use QPolygon::containsPoint() so that you click on the triangle to select the slider you want to move.
    This means that even if the two sliders are at the same location, you can still select the one that you want.

Changes for DeepSkyStacker 6.2.1
================================

1.  Bug fix: Set image adjustment controls to default when a stacked image is loaded.

2.  Bug fix: Correct zeroing of colour balance controls after apply.

3.  Increase range of ASinH beta (stretch factor) from [0.0, 1000.0] to [0.0, 2000.0]

4.  Bug fix: If a new image was loaded in the Processing pane with preview active, and was smaller than the previous image,
   then it was displayed in the upper left quadrant of the old image.  If the new image was larger, then only the upper
   left quadrant (the size of the smaller image) of the new image was displayed.

5.  Bug fix: Selecting Super-Pixel mode for FITS files results in assertion failures in CGrayBitmapT::CheckXY().
   Super-pixel mode should have been set for the bitmap *after* reading the FITS file into it, not before.  It
   would appear that this problem dates back to before 2018.

6.  Relocate the check-box for controlling the display of Shadow and Highlight clipping to the Processing Panel,
   as it will be more obvious there.

7.  Add a Mid-tone Transfer Function (MTF) Transformation (or Stretch) with an Auto-stretch capability.  I'm most
   grateful to Amila Karunarathna for contributing this.

8.  Remove the degree symbol from the angle column in the image list display and add it to the column header.

9.  If all light frames are FITS files with valid World Coordinate System (WCS) data and the option to use
   WCS data is set in the stacking settings, then this data should be used to determine the image offsets and
   rotation rather than calculating them from the image data (which can take a long time).

10. Relocate the "Use FITS WCS Data" check box to the "Light" tab of the "Stacking Settings" dialogue.

Changes for DeepSkyStacker 6.2.0
================================

1.  Change the UI for the Raw/DDP Processing settings so that the choice of white balance processing is made much clearer.

2.  Change the code so that (in most cases) the Qt Widgets based File Open Dialog is only used on Linux, so that external
    drives are visible on macOS.    The exception is "Save picture to file..." which needs to use the Qt Widgets based
    version.

3.  Update Libraw to 0.22

4.  Bug fix: When we converted to use vcpkg for building dependencies, the build of the Libraw package didn't include
    support for X3F files which was needed for support of some Fujitsu and Sigma cameras.   This has now been resolved
    by creating an overlay port with the necessary build options.

5.  Changes to support adjustment of TIFF images.   This is needed when processing TIFF files from (for example) the Dwarf
    Mini which uses 15 second exposures which are very dark.   Increasing the image brightness by (say) a factor of 4.5
    allows the images to be registered and stacked which wasn't possible previously.

6.  Re-design image adjustment so that adjustments are applied after calibration frames have been applied for 
    registration and stacking, rather than while the image files are being read in the first place which caused
    problems with calibration.   These changes should solve problems with incorrect calibration when intensity
    or colour channel adjustment is used.

    Also redesign the UI for DDP (Digital Development Processing) Settings (was Raw/FITS DDP Settings).

    Image adjustment now applies to all image types, rather than just RAW and FITS images

7.  Bug fix: TIFF output files didn't always report the total exposure time.

8.  Bug fix: Resolve crashes in Avx256Stacking::pixelPartitioning() when using AVX (SIMD) which were caused by a data
    vector over-run when reading a 32 byte block of pixel data using SIMD instructions.  Over-allocating the vector used
    to store pixel data in the InitInternals() function of the "GrayBitmap" class ensures that reading the final valid pixel
    values from the vector will no longer result in an over-run.

9.  Bug fix: Loop in AVX code over-running bounds in Avx256BezierAndSaturation::avx256LowerBoundPs().

10. Bug fix: Crash in StackingDlg::eventFilter() during shutdown when run under Address Sanitizer.

11. Bug fix: Undefined behaviour in the quickMedian code in avx_output.cpp when a negative lower bound, or an upper 
    bound greater than valid for the datatype was passed to the lambda.

12. Bug fix: Correct the calculation used for the estimated remaining time displayed by the progress dialogue.

13. Bug fix: When using "Compute the number of detected stars" from the Register Settings dialogue, the image
    adjustments from DDP settings were not applied.

14. Bug fix: Register Settings dialogue was losing changes.

15. Improve the Quality Chart FWHM plot by replacing FWHM more than three standard deviations above the median
    value with the median value before processing.  This prevents very bright stars from dominating the plot.

16. Major re-design of the "Processing" panel.  The old controls have been removed and replaced with a control
    to perform an inverse hyperbolic sine stretch of the image with the ability to preview the changes.

17. Issue an error message for problems reading a broken FITS file instead of throwing an exception.

18. Bug fix: Crash in ProcessingDlg code if image load fails.  StackedBitmap code wasn't returning the error code
    when the load failed.

19. Clean up error handling in StackingDlg when asynchronous image load fails.

20. Colourise the pixel information display on the Stacking pane, and add the same to the Processing pane.

21. Add a tab to the processing controls to allow colour balance adjustment.

22. Japanese translation for DeepSkyStacker.  ありがとうありがとう (Thank you very much) to
    三浦 修 (Miura Shu) for this contribution.

23. Bug fix: Crash in StackedBitmap::normalise when processing a monochrome stacked image.

24. Change so that each tab on the Processing pane has its own apply button.

25. Reduce sensitivity of adjustments to Colour Balance.

26. Provide tooltips for the Undo and Redo buttons showing what they will do.

27. Bug fix: An exception was thrown for "invalid deque<T> subscript" if an image wasn't loaded
    in the processing pane and any of Copy to clipboard, Create a Star Mask or Save image were selected.

28. Japanese help files contributed by 三浦 修 (Miura Shu), thank you once again.

29. Corrections to the French help files kindly provided by Luc Coiffier.

Changes for DeepSkyStacker 6.1.3
================================

1.  Improve handling of images in the processing tab where the greatest pixel value was well below the maximum.  This
    could result in the image being displayed "whited out".

2.  Add a new background calibration method that simply offsets the pixel values so that the background level is adjusted to 
    be the same as that of the reference frame.

3.  Bug fix: Null pointer dereference causing an abend when using stacking methods other than Average, Entropy Weighted	
    Average or Maximum methods when running on Linux or macOS.

4.  Change the default Background Calibration Method to be Offset instead of Rational.

Changes for DeepSkyStacker 6.1.2
================================

1.  Critical Bug fix: Fix problem stacking multiple groups - all files from all groups were being stacked for each group!

Changes for DeepSkyStacker 6.1.1
================================

1.  Support for writing and reading compressed FITS files.  Writing of compressed files is enabled by a check box
    on the Intermediate Files tab of the Stacking settings dialogue.  Please be aware that floating point FITS images
    (which have BITPIX = -32 or -64) usually contain too much “noise” in the least significant bits of the mantissa
    of the pixel values to be effectively compressed with any lossless algorithm. Consequently, floating point images
    are first quantized into scaled integer pixel values (thus throwing away much of the noise) before being
    compressed with the specified algorithm (either GZIP, Rice, or HCOMPRESS). This technique produces much higher
    compression factors than simply using the GZIP utility to externally compress the whole FITS file, but it also
    means that the original floating value pixel values are not exactly preserved.

2.  FITS files will now be written with the extension .fits rather than .fit or .fts.

3.  Resolve problem of 0xC0000409 abend at startup when the user's "Documents" directory path contained non-Latin1
    characters.

4.  Update build to use Qt 6.10.0, boost 1.88 and libtiff 4.7.1

5.  Bug fix: The names of the intermediate files were created incorrectly.   The stem for the file name
    used the content of the input filename up to but not including the first '.' character.
    It should have used up to but not including the last '.' character.

6.  Bug fix: Incorrect master flat files were created when bias frames were being used.   This bug was
    introduced during the development of 6.1.0.

7.  Update build so that Exiv2 png file support is included (along with bmff).
    This fixes the problem where an assertion was thrown when opening PNG files.

8.  Bug fix: Nasty problem with save/restore of Workspace settings to and from files.  Trailing end-of-line wasn't
    trimmed off and also datatype information was often lost.  This error dates back to DeepSkyStacker 5.1.0 :(

9.  Set correct bit-depth for images in DeepSkyStackerLive - was defaulting to 16 bits for 8-bit images.

10. Change to FITS compression support code to work round problems with () and [] in file-ids.

11. Update exiv2 to 28.7#1

12. Always use the Qt Widgets based File Dialog for consistency and also so that (e.g.) both .cr2 and .CR2
    files are found with a file filter that specifies *.cr2

13. Add the capability to produce "Contour Plots" of FWHM and "Star Eccentricity" for an image.
    If the image has been registered, right click on the row with the image information in the list of images and
    select "Star Quality Chart".  This may be useful to assess issues such as camera tilt.
    Please note that it can take a while (about a minute or so) to produce the chart.

    To make effective use of this I suggest using an image with an even distribution of similarly bright stars.
    It may help to register the image using a manually selected star detection threshold so that a fairly large
    number of stars are detected (perhaps in the high hundreds).

14. Add a display of the colour of the pixel under the mouse pointer.

15. Change the code used to determine the major and minor axes of a star image and thus the eccentricity value.
    The old code wasn't robust and often returned a minor axis size that was larger than the major axis size.
    This resulted in a computed eccentricity value that was "Not a Number".

16. Bug fix: Correct loading of 16 bit monochrome PNG files. The pixel values were being incorrectly scaled.
    Also correct gamma transformation code for 16 bit monochrome and 48 bit colour images.

17. Add the capability to produce a "Contour Plot" of the intensity levels of a flat.
    To produce the plot, right click on the row with information about the flat file in the list of images and
    select "Flat Contour Chart".   This may be useful for assessing the telescope's collimation.

18. The star registration and alignment code was updated so that it will find more stars in automatic mode.
    As a result, fewer images should be rejected for stacking (showing "NC" in the columns dx, dy, and angle).
    This was originally left off the list of changes made in 6.1.1.

Changes for DeepSkyStacker 6.1.0
================================

1.  Both macOS (Ventura 13.4 and upward) on both ARM and x86_64 systems and also Linux are now supported.
    The Linux version is built on Lubuntu 22.04 (Jammy Jellyfish) and should work on most recent Linux systems.

2.  Remove final traces of the old Score metric (e.g. from the info.txt files where it was called OverallQuality).

3.  Bug-fix: Change to the progress dialogue to prevent it stealing focus.

4.  Set code page to utf-8 so that Exiv2 can read files with fileids such as: C:\Τεστερ\ABM8W.jpg

5.  When starting DeepSkyStackerLive, create a DSSLive.settings file with "default" settings if it does not exist.

6.  Correct the code that checks for SIMD support on Linux.   It wasn't working correctly.

7.  Add code to invoke kchmviewer on Linux and uchmviewer on macOS to display the help, and ship uchmviewer inside
    the DeepSkyStacker.app bundle.

8.  Changes to associate an icon with .dssfilelist files and to provide DeepSkyStackerLive with its own icon.

9.  Ensure that Visual C++ runtime build 35211 is installed.

10. Update CFITSIO to 4.6.2

11. Bug fix: SIGSEGV on Linux caused by incorrect call to TIFFSetField for EXIFTAG_CFAPATTERN

12. If the user specifies a filelist name without an extension, add .dssfilelist

13. Allow specification of the maximum number of processing threads to be used for registration and stacking
    in the Settings/Stacking Settings dialogue.  The default is set to the number of logical processors,
    but this can be changed.  We recommend a maximum of 8 even though the default will be higher if you have
    more processors available.

14. Bug fix: Some translatable strings were not being updated when the language was changed.

15. Bug fix: SIGILL crashes on Linux running on processors that didn't support AVX2.
    A major re-structuring of the AVX code was needed to resolve this.

16. Work round for nasty g++ problem: std::vector elements of AVX data types were incorrectly aligned which
    caused a SIGSEGV (crash).

17. Upgrade Qt to 6.9.1, and LibRaw to 21.4

18. On Linux and macOS, the help viewer wasn't closed when DeepSkyStacker was closed.

19. Bug fix: Fix problems introduced by AVX code restructuring. Seestar problems and Drizzle not working.

20. Some code cleanup of the changes made for AVX code restructuring.

21. Bug fix: The name of the html summary file was created from the file list file name incorrectly.
    It was appending .html to the content of the filename up to but not including the first '.' character.
    It should have used up to but not including the last '.' character.

22. Implement SIMD decoding for GRBG and BGGR Bayer patterns.
	
Changes for DeepSkyStacker 5.1.10
=================================

1.  Add code to FITSUtil.cpp to process FITS keywords DATAMIN and DATAMAX when reading floating point FITS files.
	If present use these to determine the minimum and maximum pixel values instead of scanning the image data which
	gave inconsistent image scaling.
    This should be a) much faster, and b) should result in consistent image scaling.
	
    Also write these keywords when writing floating-point FITS files.

2.  Bug fix: Fix rounding error in "stack recap" dialogue in calculation of total exposure time.

3.  Bug fix: Resolve problems with handling of saving filelist (empty extension amongst others).

4.  Bug fix: Resolve problems with the ProcessingSettings dialogue.

5.  Bug fix: Ensure that Visual C++ runtime build 34438 is installed.

6.  Remove obsolete Score metric.

7.  If a crash occurs in the Visual C++ redistributable code, then issue a message saying:

	DeepSkyStacker has crashed in the Visual C++ Redistributable code, probably because that is back-level.
	Please download the latest version of the Visual C++ Redistributable from the Microsoft website.

	    https://aka.ms/vs/17/release/vc_redist.x64.exe

	and then run it, selecting the "Repair" option

8.  Make sure the installation deletes old versions of the Visual C++ Redistributable files from the installation directory.

9.  Bug fix: Open picture file should use the Linear transformation not log(Sqrt) so that the image is displayed correctly.

10. Work round problem of Visual C++ not driving the dtor of the global scope "Trace Control" object with the result
    that the trace file was not being deleted.
	
11. Implement default values for FITS keywords DATAMIN and DATAMAX which can be set using FITS/DDP settings


Changes for DeepSkyStacker 5.1.8
================================

1. Bug fix: When saving the project to a file-list, a default file name is suggested which is equal to the name of the current directory.

2. Bug fix: The circles around the stars and the comet stayed even after clearing the file list.

3. Lower the minimum detection threshold for registering from 2% to 1%.

4. Bug fix: Crash caused by trying to de-bayer 32 bits FITS files with the method AHD.

5. Bug fix: AVX support to prevent Illegal Instruction problem on earlier CPU types (e.g. Xeon X5650).

6. Bug fix: Add check box to control display of Black/White clipping in Processing panel.

7. Bug fix: Custom rectangle produces a partly empty stacking result when the SIMD acceleration is turned ON.

8. Implement an automatic threshold for star detection (which is the default) and a much better image quality indication (Quality) which is a
   Gaussian mean of star quality as compared to the Score which was the sum of all star qualities (calculated differently) and was dependent
   on the number of stars as well as their quality.

   The automatic threshold will be in the range 0.05% and 100%, and the target number of stars is ~50.

   The new Quality metric is primarily based on the average circularity ("roundness") of the stars in the image. It is
   largely independent of the number of detected stars.

   The background level, to which the star detection threshold refers, is now calculated locally per 250x250 pixel square rather than
   globally over the entire image.  This compensates for any background illumination gradients.

   All light frame sorting criteria have been switched to use the new Quality value instead of the Score (e.g. for stacking the best x% light frames).

   The first light frame to register will be either the first in the frame list, or the reference frame (if one was chosen). If auto-threshold
   is used, the detected threshold of this light frame will serve as the basis for the threshold search of the following frames.

   We suggest that you ensure that the first registered light frame is not significantly darker then the other frames (brighter is no problem),
   otherwise the number of detected stars might be very high.

9. Bug fix: Computation of the final star centres has been corrected. The old version was slightly biased towards left/up of the real centre.

10. Finish conversion of code to Qt - there should be no MFC stuff left.

11. Upgrade LibRaw to 0.23.1

12. Upgrade LibTIFF to 4.7.0

13. Bug fix: Fix broken handling of Up-Arrow, Right-Arrow, Down-Arrow, Left-Arrow; Page-Up and Page-Down keys for the sliders of the gradient control.

14. Bug fix: Attempting to load a FITS file from the image list failed with a message: "Failed to load ...".   This was caused by a change in the Mime
    types database shipped with the latest version of Qt.  It used to assign a type of "image/fits" to FITS files, but now assigns "application/fits".

15. Remove the code to check for LibRaw support of a camera.  The data in the camera list wasn't really good for that check and resulted in false
    negatives and false positives however hard we tried to "tweak" the code.

    This shouldn't cause any problems as a "not supported" decision simply resulted in a single warning message.

16. Bug fix: Add a small windows resource file so the application icon gets set.

17. Write all output text streams to a QByteArray buffer, and then use a single QFile::write() to write them.

18. Changes to allow the DeepSkyStacker main window to display correctly on a monitor with an effective size of 1280*720 (1920*1080 at 150% scaling).
    This was achieved by moving the controls for the processing panel into the lower dockable window and allowing the displayed image to have a
    minimum height of 100 pixels.   If you need to show the image larger, undock the lower dock window.

19. Add translations for Simplified Chinese thanks to 张博 (Zhang Bo).

20. Changes to DeepSkyStackerLive to use the new Quality metric instead of Score.

21. Bug fix: Fix for handling of save file-list.

22. Bug fix: Correct calculation of ellipse for star registration.  Was using 210 degrees not 270 degrees.

23. Bug fix/enhancement: Changes to support RAW files from monochrome cameras such as the Leica M series.

24. Resolve problems with editing controls on Processing Panel.

25. Add code to FITSUtil.cpp to process FITS keywords DATAMIN and DATAMAX when reading floating point FITS files.   If present use these to determine
    the minumum and maximum pixel values instead of scanning the image data.
    This should be a) much faster, and b) should result in consistent image scaling.
    Also write these keywords when writing FITS floating point files.

Changes for DeepSkyStacker 5.1.6
================================

1. Bug fix: The Image List dock widget was not always visible (e.g. after DSS was maximised and then closed with the processing dialog visible).

2. Modify CFITSIO 4.3.0 to support UTF-8 file names.  The fix has been submitted to the FITSIO team who look like they will adopt it.

3. Bug fix: Bright stars had a black centre (another cause of this fixed).

4. Support for non-ASCII characters in the path of the trace file.

5. Support for non-ASCII characters in the interprocess file lock.

6. Support for non-ASCII characters in the data to be written to the trace file.

7. Bug fix: Crash calling getValue() for colour images.

8. Bug fix: Problems with handling the name of directory for temporary file

9. Bug fix: Monochrome JPEG and PNG images wouldn't load.

10. Show white clipping and dark clipping in the Processing panel editing function as Red and Blue respectively.  Provide an option to enable/disable this.

11. Bug fix: Error processing colour TIFF files - code was checking for CFA information when it should not have.

12. Bug fix: File groups messed up after clearing the image list.

13. Bug fix: The output file did not have an appended file number when created from a file list name.

14. Bug fix: If another file list is selected the output file name was not updated.

15. Make the default path for a new file list the parent folder of the first light frame.

16. Bug fix: Unable to load monochrome JPEG or PNG files.

17. Bug fix: The picture list lost focus as an image finished loading.

18. Bug fix: FITSUtil::Open() did not correctly parse a FITS DATE-OBS or TIME-OBS containing milliseconds.

19. Bug fix: A number of problems with star and comet editing were fixed thanks to Martin Toeltsch.

20. Bug fix: Remove developer debugging code that required a C:\temp directory and just exited if it wasn't there.

21. Insert a "-" character beween filelist name and numeric suffix so the output file is called e.g.: NGC7331-001.tif rather NGC7331001.tif

22. Bug fix: Allow only one frame to be selected as the "reference frame".

23. Bug fix: Crash during startup while initialising the "Workspace" which caches the settings.

24. Bug fix: Crash during startup initialising ImageListModel array of icons.

Changes for DeepSkyStacker 5.1.5
================================

1. Write Intermediate TIFF format files with COMPRESSION_NONE.  Final output files will still be compressed.

2. Remove any .stackinfo.txt files that already exist when re-registering images.
   This prevents incorrect registration of images when changing stacking settings and de-Bayer settings.

3. Change Raw/FITS DDP settings so that the Bayer transformation (Bilinear/AHD/Drizzle/SuperPixel) on the two tabs “mirror one another”.
   That’s to say if you change those settings on the FITS tab, then the RAW tab is also changed and vice-versa.
   There are no longer separate settings for the Bayer transformation for RAW and FITS (which has caused problems in the past).

4. Bug fix: Revert change to create masters as float - it caused incompatibility problems.

Changes for DeepSkyStacker 5.1.4
================================

1. Upgrade CFITSIO library to 4.2.0

2. Always create a trace file in the DeepSkyStacker sub-folder of the user's Documents folder.  The file will be called e.g.

	DSSTrace_yyyy-mm-ddThh-hh-ssZ.log where the timestamp is GMT (UTC) time.

	The trace file will be deleted on normal application exit, but retained in the event of an exception.
	An option is provided to keep the file.

3. Add both Main Group and Group 1 at startup.

4. Initial code changes for Qt 6.5.1 Dark/Light Theme support

5. Add an option to turn off beeps on completion of registering/stacking.

6. Toolbar display improved (no square boxes round active/hovered buttons).

7. Upgrade libtiff to 4.5.0

8. Add code to handle TIFF tags TIFFTAG_CFAREPEATPATTERNDIM and TIFFTAG_CFAPATTERN when processing TIFF files in CFA format. These tags are defined in the TIFF/EP standard.
   Add code to handle EXIF tag EXIFTAG_CFAPATTERN which is defined in the EXIF standard.
   This allows automatic detection of the CFA pattern needed to decode the file.
   The only files that DSS writes as TIFF in CFA format are some of the master files.
   All other TIFF output files will remain RGB.

9. Change compression of TIFF format master files to use PKZIP Deflate instead of no compression.

10. Change default compression for saving images to PKZIP Deflate (was NONE).

11. Convert DeepSkyStackerLive to Qt.

12. Use floating point instead of 16-bit fixed point for master files.  Old master files will still work.

13. Prevent undocked sidebar and image list windows from being closed (never to be seen again).

14. Suppress warning message "ZIPEncode: Encoder error: buffer error." when writing TIFF files.

15. Remove Microsoft CGI+ dependency for loading jpeg and png images.

16. FITS output files didn't contain the number of images in the stack.  Save this using FITS keyword NCOMBINE, also report the number of images when loading FITS images.

17. Bug fix: Correct code for reading floating point FITS files (the value was incorrectly normalised - e.g.: 256.0 was read back as 259.996).

18. Bug fix: Value of FITS SOFTWARE keyword in output file truncated after first character.

19. Bug fix: Unable to stack images with no stars when using Alignment set to "No Alignment".

20. Improve handling for FITS DATE-OBS keyword.  DATE-OBS in the output file will now be set to the value of DATE-OBS from the first input file or, failing that, the creation timestamp or last modification timestamp of the file whichever is earlier.

21. Processing/Save picture to file... did not preserve FITS keywords when the final autosave file was written as a FITS file.

22. Bug fix: Delete key to delete images from the list didn't update the information lines.

23. Bug fix: Clear list didn't reset the status bar message.

24. Work around for Qt bug (QTBUG-46620) with restoring application position and size when re-opening the application after it was closed when maximised.

25. Mouse wheel zooming worked the opposite way from most other applications, now changed to be compatible.

26. Extend exposure time edit control to 4 decimal places instead of 3.

27. Check lights when loaded using either "Open picture files" or using Drag/Drop.

28. Correct Intermediate Files tab of Stacking parameters.  "Create a calibrated file ..." and "Create a registered/calibrated file ..." were inadvertently switched when porting the code for version 5.

29. Bug fix: Saving the intermediate calibrated image in de-Bayered format resulted in a corrupt file.

30. The comet position interpolation code has been re-written by Martin Toeltsch (thank you Martin).  Now you need only to:

    o Mark the position of the centre of the comet in 2 light frames with a large temporal distance (ideally the first and the last light frame in chronological order).

    o Marking the comet centre in additional light frames can potentially improve the results.

31. Change some of the colours used when the Windows Dark Theme is in use so that they are easier to read.

32. Revert change made for number 26 - QTimeEdit doesn't work right with 4 decimals.

33. Bug fix: Magnifying glass over image area was still displayed when mouse was moved directly to another window.

34. Bug fix: Selecting/Deselecting "Create a calibrated file for each light frame" should also Enable/Disable "Save a debayered image..."

35. Bug fix: Unable to cancel Registering or Stacking because the ProgressDlg was disabled (it had the wrong parent).

36. Bug fix: Save/Restore of docked window sizes (Explorer Bar, Picture List) wasn't working.

37. Update zlib to 1.3 (from 1.2.11).

38. Bug fix: Switching away from Settings/Output tab and then switching back reset the values to status quo ante.

39. Bug fix: Output file name when using file list name as the output name was incorrectly set to (e.g.) Batch1.tif when using a file list with a name Batch1.xxx.dssfilelist

40. Clear image list at end of batch stacking.

41. Upgrade CFITSIO library to 4.3.0

42. Bug fix: If a recommended setting is clicked to activate it the revised recommendations are appended to the browser when it should be cleared before they are displayed.

43. Bug fix: DSS-CL: If an output file is named specifically with the /O: parameter, this output file is always used. If it is omitted, it will generate a unique output file instead.

44. Bug fix: DSS-CL: If the compression level for a TIFF file is set via the /OCx parameter, this is now honoured.

45. Bug fix: When registering a set of images with different exposure times, the progress dialogue restarted counting at 1 and the progress bar was reset to 0 for each different exposure. The estimated time for completion got completely confused, and the progress bar reached 100% a number of times.

46. Bug fix: Prevent TIFF code issuing TIFFSetField: D:/dss.tif: Unknown pseudo-tag 65557, by only setting TIFFTAG_ZIPQUALITY if compression is set to COMPRESSION_DEFLATE.

47. Change the minimum update interval for the progress dialog to 0.1s (was 1s).

48. Bug fix: Units on the Processing pane's Luminance tab were displayed incorrectly as Å° instead of °.

49. Bug fix: Deadlock in DSSLive when stacking FITS files because CFITSReader::Read() didn't issue an End2() call to match the Start2() call.

50. Bug fix: Null pointer passed to XYSeries::append() by ChartTab.cpp.  Some code tidyups as well.

51. Add "How To" information to the help for the image editor built into DeepSkyStacker. This includes a short screen capture movie.

52. Resolve problem of clipped controls on processing page when the native language is set to Japanese.

Changes for DeepSkyStacker 5.1.3
================================

1. Possible bug fix - DeepSkyStacker terminated at startup when running on ARM version of Windows 11 in x64 emulation mode.  Unable to test.

2. Bug fix - A corrupt info.txt file caused an infinite loop.

3. Diagnostic added - Report processor architecture and processor type in trace file and to stderr at startup.

4. Bug fix - Stacked FITS images in SuperPixel mode were displayed only in the top left corner.

5. Bug fix - Resolve occasional odd problems when using edit stars mode.

6. Bug fix - DeepSkyStackerCL was only displaying the help text regardless of command line input.

7. Enhancement - Reinstate Image Properties as a Qt based dialogue to allow changing e.g. exposure for multiple images at once

8. Bug fix - Fields in the image list and the group tabs were not updated when switching to another language.

9. Bug fix - remove all "Set Black Point to Zero" recommendations from "Recommended Settings"

10. Bug fix - Invalid input in RAW/DDP settings for scale factors caused an assertion failure

11. Bug fix - correct handling of file types (TIFF/FITS) in DeepSkyStackerCL for intermediate and final files

12. Bug fix - correct handling of Stacking Mode (Standard/Mosaic/Intersection/Custom)

13. Bug fix - unable to select a custom rectangle immediately after opening image file

14. Bug fix - fileids in filelist files were being incorrectly written as ANSI not UTF8

15. Bug fix - the selection for a custom rectangle was not always visible

16. Enhancement - reduce the minimum size for the image list to be two rows

17. Bug fix - correct problems with drag drop of a directory.

18. Enhancement - if Custom Rectangle mode is read from a filelist or settings file, switch to Intersection mode.

19. Bug fix - correct handling of reference frame in filelist.

20. Bug Fix - FITS/DDP choice of Camera was not being handled correctly.

21. Bug fix - ensure that reference frame is used a) when checked, and b) when not checked

22. Bug fix - Register settings set a value of 0 for the luminance threshold when it was initially set to 20.

Changes for DeepSkyStacker 5.1.0
================================

1. The bulk of the code for the "Stacking" panel has been converted to Qt.  This includes a completely reworked image display.

2. The image list can now be undocked from the bottom of the Stacking panel so that it operates as a separate window.
   The "Explorer" bar (left panel) can also be undocked.

3. It is now possible to rename all groups with the exception of the initial group (Main Group).

4. Some fields in the image list (Type, ISO/Gain, and Exposure) can be double-clicked to change the values.

5. A large number of internal changes have been made with the intent of facilitating future enhancements and/or to improve processing.

6. SIMD (Single Instruction Multiple Data - also known as Advanced Vector Extensions or AVX) support for decoding raw images and for
   registration and stacking of RGGB images.  It *can* deliver dramatic reductions in processing times, but it depends on your
   processor and clock speed, so don't assume it will be faster.
   As an example, Martin Toeltsch (who wrote the code) reports times to process 10 Nikon NEF files (on his computer):

	Without SIMD  52s
	Using SIMD    8s
	
   This also works for GBRG images so Canon CR2 files will benefit from this work as well.   
	
7. Some further tuning of the OpenMP (multi-processor support) has been done.

8. The "Stacking" panel image display now caches the last twenty images displayed, so you can use it as a "blink comparator"

9. The configured settings that are stored in the Windows registry are not compatible with earlier releases which stored them in the registry hive:

   HKCU\Software\DeepSkyStacker\DeepSkyStacker

   so now the settings are held in a separate registry hive:

   HKCU\Software\DeepSkyStacker\DeepSkyStacker5

10. The "Processing" panel is still running MFC code but has minor changes to allow it to work as a child of a Qt window.

11. The location for storing DeepSkyStacker settings files has changed from %ProgramData%\DeepSkyStacker (typically C:\ProgramData\DeepSkyStacker)
   to %AppData%\DeepSkyStacker\DeepSkyStacker5 (typically C:\Users\<username>\AppData\Roaming\DeepSkyStacker\DeepSkyStacker5).
   You may wish to copy any old settings files to the new location.

12. A file association is now created during installation so that .dssfilelist files will be opened by DeepSkyStacker.

13. Add code to capture non C++ exceptions (e.g. SIGINT, SIGILL, SIGFPE, SIGSEGV, and SIGTERM) and write a debugging backtrace to stderr and to the trace file if active.

14. Change message for incompatible images to report the reason.

24. Registering and stacking now overlap processing with reading the images.   For n images where time to load each image is L
   and time to process each image is P, the total time will now typically be n*L + P (when L > P) or L + n*P.
   Typically, the time to load the images will predominate on faster systems or those that use real disk drives.

15. Remove manual setting of "Set Black Point to Zero", this is now determined automatically.

16. Enable the Comet tab in Stacking Settings when it is invoked from Register Settings and Comet data is available.

17. Change LibRaw supported camera list so that "Olympus OM-1" is recognised as well as "OM Digital Solutions OM-1"

18. Update Libraw to 0.21.1

19. Bug fix - active tab jumped back to Main Group after drop of files when another group was active.

20. When loading a file list that contains a file that's already loaded, report this using QErrorMessage instead of QMessageBox.
   This will allow the message to be suppressed by the user.
