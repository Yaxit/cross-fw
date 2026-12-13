import math
import re
import unittest
from pathlib import Path

import numpy as np

try:
    import torch
    import torchaudio
except ImportError:
    torch = None
    torchaudio = None


SAMPLE_RATE_HZ = 8000
FFT_SIZE = 256
HOP_LENGTH = FFT_SIZE // 2
FFT_BINS = FFT_SIZE // 2 + 1
MEL_BINS = 40
MFCC_COEFFS = 20
MODEL_FRAMES = 124
MFCC_FMIN_HZ = 20.0
MFCC_FMAX_HZ = 3800.0
LOG_EPSILON = 1e-6
NORMALIZED_RMS_TARGET = 0.1

WORKSPACE_ROOT = Path(__file__).resolve().parents[1]
FIXTURE_DIR = WORKSPACE_ROOT / "main" / "test"


def load_float_fixture(name: str, expected_float_count: int) -> np.ndarray:
    fixture_path = FIXTURE_DIR / name
    fixture_text = fixture_path.read_text(encoding="utf-8")
    hex_values = re.findall(r"0x([0-9A-Fa-f]{2})", fixture_text)
    raw_bytes = bytes(int(value, 16) for value in hex_values)
    floats = np.frombuffer(raw_bytes, dtype="<f4")
    if floats.size != expected_float_count:
        raise AssertionError(
            f"fixture {name} expected {expected_float_count} floats, found {floats.size}"
        )
    return floats


def load_dct_fixture() -> np.ndarray:
    fixture = load_float_fixture("s0_dct_mat.h", MFCC_COEFFS * MEL_BINS)
    return fixture.reshape(MEL_BINS, MFCC_COEFFS).T


def load_raw_fixture() -> np.ndarray:
    return load_float_fixture("s1_raw.h", SAMPLE_RATE_HZ * 2)


def load_normalized_raw_fixture() -> np.ndarray:
    return load_float_fixture("s2_raw_norm.h", SAMPLE_RATE_HZ * 2)


def load_mel_fixture() -> np.ndarray:
    fixture = load_float_fixture("s3_mel_specgram.h", MEL_BINS * MODEL_FRAMES)
    return fixture.reshape(MEL_BINS, MODEL_FRAMES)


def load_mfcc_fixture() -> np.ndarray:
    fixture = load_float_fixture("s4_mfcc.h", MFCC_COEFFS * MODEL_FRAMES)
    return fixture.reshape(MFCC_COEFFS, MODEL_FRAMES)


def hz_to_mel(hz: float) -> float:
    return 2595.0 * math.log10(1.0 + (hz / 700.0))


def mel_to_hz(mel: float) -> float:
    return 700.0 * ((10.0 ** (mel / 2595.0)) - 1.0)


def firmware_window() -> np.ndarray:
    indices = np.arange(FFT_SIZE, dtype=np.float64)
    return 0.5 * (1.0 - np.cos((2.0 * math.pi * indices) / FFT_SIZE))


def build_firmware_mel_filterbank() -> np.ndarray:
    mel_min = hz_to_mel(MFCC_FMIN_HZ)
    mel_max = hz_to_mel(MFCC_FMAX_HZ)
    mel_step = (mel_max - mel_min) / float(MEL_BINS + 1)
    mel_points = [mel_min + mel_step * index for index in range(MEL_BINS + 2)]
    hz_points = [mel_to_hz(point) for point in mel_points]
    filterbank = np.zeros((MEL_BINS, FFT_BINS), dtype=np.float64)

    for mel in range(MEL_BINS):
        left_hz = hz_points[mel]
        center_hz = hz_points[mel + 1]
        right_hz = hz_points[mel + 2]

        for bin_index in range(FFT_BINS):
            bin_hz = (bin_index * SAMPLE_RATE_HZ) / FFT_SIZE
            weight = 0.0

            if left_hz <= bin_hz <= center_hz and center_hz > left_hz:
                weight = (bin_hz - left_hz) / (center_hz - left_hz)
            elif center_hz < bin_hz <= right_hz and right_hz > center_hz:
                weight = (right_hz - bin_hz) / (right_hz - center_hz)

            filterbank[mel, bin_index] = weight

    return filterbank


def build_firmware_dct_matrix() -> np.ndarray:
    dct_matrix = np.zeros((MFCC_COEFFS, MEL_BINS), dtype=np.float64)
    scale = math.sqrt(2.0 / MEL_BINS)

    for coeff in range(MFCC_COEFFS):
        row_scale = math.sqrt(1.0 / MEL_BINS) if coeff == 0 else scale
        for mel in range(MEL_BINS):
            dct_matrix[coeff, mel] = row_scale * math.cos(math.pi * (mel + 0.5) * coeff / MEL_BINS)

    return dct_matrix


def waveform_to_power_spectrum(frame: np.ndarray) -> np.ndarray:
    assert frame.shape == (FFT_SIZE,)
    spectrum = np.fft.rfft(frame.astype(np.float64) * firmware_window(), n=FFT_SIZE)
    return np.square(np.abs(spectrum))


def waveform_to_power_spectrogram(waveform: np.ndarray) -> np.ndarray:
    assert waveform.ndim == 1
    frame_count = 1 + (waveform.shape[0] - FFT_SIZE) // HOP_LENGTH
    assert frame_count == MODEL_FRAMES
    spectrogram = np.zeros((FFT_BINS, frame_count), dtype=np.float64)

    for frame_index in range(frame_count):
        start = frame_index * HOP_LENGTH
        frame = waveform[start : start + FFT_SIZE]
        spectrogram[:, frame_index] = waveform_to_power_spectrum(frame)

    return spectrogram


def firmware_mfcc_from_power_spectrum(power_spectrum: np.ndarray) -> np.ndarray:
    mel_energies = build_firmware_mel_filterbank() @ power_spectrum.astype(np.float64)
    log_mel_energies = np.log(mel_energies + LOG_EPSILON)
    return build_firmware_dct_matrix() @ log_mel_energies


def firmware_mfcc_from_waveform(frame: np.ndarray) -> np.ndarray:
    return firmware_mfcc_from_power_spectrum(waveform_to_power_spectrum(frame))


def firmware_log_mel_spectrogram_from_waveform(waveform: np.ndarray) -> np.ndarray:
    power_spectrogram = waveform_to_power_spectrogram(waveform)
    mel_energies = build_firmware_mel_filterbank() @ power_spectrogram
    return np.log(mel_energies + LOG_EPSILON)


def firmware_mfcc_tensor_from_waveform(waveform: np.ndarray) -> np.ndarray:
    log_mel_spectrogram = firmware_log_mel_spectrogram_from_waveform(waveform)
    return build_firmware_dct_matrix() @ log_mel_spectrogram


def torchaudio_mfcc_reference(frame: np.ndarray) -> np.ndarray:
    if torchaudio is None or torch is None:
        raise RuntimeError("torchaudio is not installed")

    transform = torchaudio.transforms.MFCC(
        sample_rate=SAMPLE_RATE_HZ,
        n_mfcc=MFCC_COEFFS,
        dct_type=2,
        norm="ortho",
        log_mels=True,
        melkwargs={
            "n_fft": FFT_SIZE,
            "win_length": FFT_SIZE,
            "hop_length": HOP_LENGTH,
            "n_mels": MEL_BINS,
            "f_min": MFCC_FMIN_HZ,
            "f_max": MFCC_FMAX_HZ,
            "center": False,
            "power": 2.0,
            "normalized": False,
            "norm": None,
            "mel_scale": "htk",
            "window_fn": torch.hann_window,
        },
    )

    waveform = torch.tensor(frame, dtype=torch.float32).unsqueeze(0)
    return transform(waveform)[0, :, 0].detach().cpu().numpy().astype(np.float64)


class FeatureFifoReference:
    def __init__(self, coeff_count: int = MFCC_COEFFS, frame_capacity: int = MODEL_FRAMES) -> None:
        self.coeff_count = coeff_count
        self.frame_capacity = frame_capacity
        self.next_frame = 0
        self.frame_count = 0
        self.data = np.zeros((coeff_count, frame_capacity), dtype=np.float32)

    def push(self, mfcc_frame: np.ndarray) -> None:
        if mfcc_frame.shape[0] > self.coeff_count:
            raise ValueError("coeff_count overflow")

        self.data[: mfcc_frame.shape[0], self.next_frame] = mfcc_frame
        self.next_frame = (self.next_frame + 1) % self.frame_capacity
        if self.frame_count < self.frame_capacity:
            self.frame_count += 1

    def export_contiguous(self, coeff_count: int = MFCC_COEFFS, frame_count: int = MODEL_FRAMES) -> np.ndarray:
        output = np.zeros((coeff_count, frame_count), dtype=np.float32)
        available_frames = min(self.frame_count, frame_count)
        start = self.next_frame if self.frame_count == self.frame_capacity else 0
        dst_offset = frame_count - available_frames

        for coeff in range(coeff_count):
            for frame in range(available_frames):
                src_frame = (start + frame) % self.frame_capacity
                output[coeff, dst_offset + frame] = self.data[coeff, src_frame]

        return output.reshape(-1)


def make_test_frame(frame_index: int) -> np.ndarray:
    return np.array([frame_index * 1000.0 + coeff for coeff in range(MFCC_COEFFS)], dtype=np.float32)


def make_waveform(seed: int) -> np.ndarray:
    rng = np.random.default_rng(seed)
    time_axis = np.arange(FFT_SIZE, dtype=np.float64) / SAMPLE_RATE_HZ
    waveform = (
        0.55 * np.sin(2.0 * math.pi * 310.0 * time_axis + 0.1)
        + 0.30 * np.sin(2.0 * math.pi * 930.0 * time_axis + 0.4)
        + 0.15 * np.cos(2.0 * math.pi * 1770.0 * time_axis + 0.2)
        + 0.03 * rng.normal(size=FFT_SIZE)
    )
    return waveform.astype(np.float64)


def normalize_waveform_rms(waveform: np.ndarray, target_rms: float = NORMALIZED_RMS_TARGET) -> np.ndarray:
    waveform32 = waveform.astype(np.float32, copy=False)
    rms = np.sqrt(np.mean(np.square(waveform32, dtype=np.float32), dtype=np.float32), dtype=np.float32)
    return waveform32 * (np.float32(target_rms) / rms)


class FixtureShapeTestCase(unittest.TestCase):
    def test_fixture_shapes_match_current_contract(self) -> None:
        self.assertEqual(load_float_fixture("s0_dct_mat.h", MFCC_COEFFS * MEL_BINS).shape, (800,))
        self.assertEqual(load_float_fixture("s1_raw.h", SAMPLE_RATE_HZ * 2).shape, (16000,))
        self.assertEqual(load_float_fixture("s2_raw_norm.h", SAMPLE_RATE_HZ * 2).shape, (16000,))
        self.assertEqual(load_float_fixture("s3_mel_specgram.h", MEL_BINS * MODEL_FRAMES).shape, (4960,))
        self.assertEqual(load_float_fixture("s4_mfcc.h", MFCC_COEFFS * MODEL_FRAMES).shape, (2480,))


class MFCCTestCase(unittest.TestCase):
    def test_firmware_dct_matrix_matches_reference_fixture(self) -> None:
        actual = build_firmware_dct_matrix().astype(np.float32)
        expected = load_dct_fixture()
        np.testing.assert_allclose(actual, expected, rtol=1e-6, atol=1e-6)

    def test_fixture_waveform_normalization_matches_reference(self) -> None:
        actual = normalize_waveform_rms(load_raw_fixture())
        expected = load_normalized_raw_fixture()
        np.testing.assert_array_equal(actual, expected)

    def test_firmware_mfcc_matches_numpy_reference_for_representative_frames(self) -> None:
        for seed in (1, 7, 23):
            frame = make_waveform(seed)
            actual = firmware_mfcc_from_waveform(frame)
            expected = firmware_mfcc_from_power_spectrum(waveform_to_power_spectrum(frame))
            np.testing.assert_allclose(actual, expected, rtol=1e-7, atol=1e-7)

    def test_mfcc_pipeline_produces_finite_values(self) -> None:
        frame = make_waveform(99)
        mfcc = firmware_mfcc_from_waveform(frame)
        self.assertEqual(mfcc.shape, (MFCC_COEFFS,))
        self.assertTrue(np.isfinite(mfcc).all())

    @unittest.skipUnless(torchaudio is not None and torch is not None, "torchaudio not installed")
    def test_firmware_mfcc_matches_torchaudio_reference(self) -> None:
        for seed in (2, 11, 31):
            frame = make_waveform(seed)
            actual = firmware_mfcc_from_waveform(frame)
            expected = torchaudio_mfcc_reference(frame)
            np.testing.assert_allclose(actual, expected, rtol=5e-4, atol=5e-4)

    def test_fixture_log_mel_spectrogram_matches_reference(self) -> None:
        waveform = normalize_waveform_rms(load_raw_fixture()).astype(np.float64)
        actual = firmware_log_mel_spectrogram_from_waveform(waveform).astype(np.float32)
        expected = load_mel_fixture()
        np.testing.assert_allclose(actual, expected, rtol=1e-4, atol=1e-4)

    def test_fixture_mfcc_matches_reference(self) -> None:
        waveform = normalize_waveform_rms(load_raw_fixture()).astype(np.float64)
        actual = firmware_mfcc_tensor_from_waveform(waveform).astype(np.float32)
        expected = load_mfcc_fixture()
        np.testing.assert_allclose(actual, expected, rtol=1e-4, atol=1e-4)


class FeatureFifoTestCase(unittest.TestCase):
    def test_full_window_export_preserves_coeff_major_axis_order(self) -> None:
        fifo = FeatureFifoReference()
        for frame_index in range(MODEL_FRAMES):
            fifo.push(make_test_frame(frame_index))

        exported = fifo.export_contiguous().reshape(MFCC_COEFFS, MODEL_FRAMES)
        for coeff in range(MFCC_COEFFS):
            for frame in range(MODEL_FRAMES):
                self.assertEqual(exported[coeff, frame], frame * 1000.0 + coeff)

    def test_wraparound_export_keeps_latest_frames_in_time_order(self) -> None:
        fifo = FeatureFifoReference()
        total_frames = MODEL_FRAMES + 6
        for frame_index in range(total_frames):
            fifo.push(make_test_frame(frame_index))

        exported = fifo.export_contiguous().reshape(MFCC_COEFFS, MODEL_FRAMES)
        expected_start = total_frames - MODEL_FRAMES
        for coeff in range(MFCC_COEFFS):
            for frame in range(MODEL_FRAMES):
                expected_value = (expected_start + frame) * 1000.0 + coeff
                self.assertEqual(exported[coeff, frame], expected_value)

    def test_partial_export_left_pads_with_zeros(self) -> None:
        fifo = FeatureFifoReference(coeff_count=4, frame_capacity=8)
        fifo.push(np.array([10.0, 11.0, 12.0, 13.0], dtype=np.float32))
        fifo.push(np.array([20.0, 21.0, 22.0, 23.0], dtype=np.float32))
        fifo.push(np.array([30.0, 31.0, 32.0, 33.0], dtype=np.float32))

        exported = fifo.export_contiguous(coeff_count=4, frame_count=5).reshape(4, 5)
        np.testing.assert_array_equal(exported[:, :2], np.zeros((4, 2), dtype=np.float32))
        np.testing.assert_array_equal(
            exported,
            np.array(
                [
                    [0.0, 0.0, 10.0, 20.0, 30.0],
                    [0.0, 0.0, 11.0, 21.0, 31.0],
                    [0.0, 0.0, 12.0, 22.0, 32.0],
                    [0.0, 0.0, 13.0, 23.0, 33.0],
                ],
                dtype=np.float32,
            ),
        )

    def test_exported_layout_matches_model_input_tensor_indexing(self) -> None:
        fifo = FeatureFifoReference()
        for frame_index in range(MODEL_FRAMES):
            fifo.push(make_test_frame(frame_index))

        exported = fifo.export_contiguous()
        tensor = exported.reshape(1, MFCC_COEFFS, MODEL_FRAMES, 1)

        sample_points = [(0, 0), (0, 17), (4, 12), (19, 123)]
        for coeff, frame in sample_points:
            expected_value = frame * 1000.0 + coeff
            self.assertEqual(tensor[0, coeff, frame, 0], expected_value)


if __name__ == "__main__":
    unittest.main()