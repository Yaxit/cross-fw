# ESP32-S3 Hotword Detector

This project now contains an ESP-IDF firmware for an ESP32-S3 hotword detector using:

- I2S microphone capture at 8 kHz
- FFT-based preprocessing and speech-band filtering with `esp-dsp`
- MFCC extraction with 40 mel bins and 20 cepstral coefficients
- A 124-frame MFCC FIFO exported in model input order
- An embedded `keyword_detector.espdl` model executed with `esp-dl`

## Build

Run the ESP-IDF build and flash flow from the PowerShell session initialized by `C:\Espressif\tools\Microsoft.v6.0.1.PowerShell_profile.ps1`:

```text
idf.py build
idf.py -p PORT flash monitor
```

Project configuration is exposed under `Hotword Detector Configuration` in `menuconfig`.

## Host-Side Preprocessing Tests

There is now a host-side preprocessing test suite in `tests_host/test_preprocessing.py` focused on the two highest-risk feature stages:

- MFCC feature generation
- FIFO export ordering for the model input tensor layout `1 x 20 x 124 x 1`

The suite includes:

- A deterministic NumPy reference for the current firmware MFCC math
- Fixture-backed parity checks for DCT, normalized waveform, log-mel spectrogram, and MFCC outputs
- FIFO tests that check push, wraparound, zero-padding, and coefficient/frame axis order
- An optional direct `torchaudio` parity test that runs automatically when `torch` and `torchaudio` are installed

### Run the Host Tests

Minimum dependency:

- `numpy`

Optional dependency for direct torchaudio comparison:

- `torch`
- `torchaudio`

Run with:

```text
python -m unittest discover -s tests_host -p "test_*.py" -v
```

If `torchaudio` is not installed, the MFCC parity test is skipped and the rest of the suite still runs.

## Current MFCC Contract

The current firmware-side MFCC settings exercised by the tests are:

- Sample rate: `8000 Hz`
- FFT size: `256`
- Hop length: `128`
- Mel bins: `40`
- MFCC coefficients: `20`
- `f_min`: `20 Hz`
- `f_max`: `3800 Hz`

If you change any of those values in `main/keyword_config.h`, update or rerun the host tests immediately.
