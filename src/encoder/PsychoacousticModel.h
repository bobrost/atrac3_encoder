#pragma once

class PsychoacousticModel {
public:
private:
/*
- provide the threshold of hearing per frequency for each frame of the encoding, dynamically changing over time.
- When using gain control, threshold should adjust frequency dependent. Measure the spectrum before and after applying gain control to determine the relative change in threshold per frequency.
- [ ] Allow a configurable maximum dB(A) for relative threshold of hearing, default 100 to match lameenc
- [ ] Probably use a sliding FFT window that is different from the DCT window, and has a step that is faster than the DCT window size. FT size does not need to match any given window size. It only needs to provide enough frequency resolution
- [ ] Quality of each encoded window should be configurable for either the RMSE of the generated PCM signal or the perceptual quality of the frequency spectrum
- [ ] 


*/
};
