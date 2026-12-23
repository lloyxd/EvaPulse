"""EvaPulse Wi-Fi & Bluetooth LE media sync client package."""

__version__ = "0.2.0"

from .checksum import make_test_payload, sha256_hex
from .constants import (
    BLE_CTRL_UUID,
    BLE_DATA_UUID,
    BLE_DEVICE_NAME,
    BLE_SERVICE_UUID,
    EVAV_HEADER_SIZE,
    EVAV_MAGIC,
    EVAV_VERSION,
)
from .evav import EvavInfo, inspect_evav, pack_evav, validate_evav

__all__ = [
    "__version__",
    "BLE_CTRL_UUID",
    "BLE_DATA_UUID",
    "BLE_DEVICE_NAME",
    "BLE_SERVICE_UUID",
    "EVAV_HEADER_SIZE",
    "EVAV_MAGIC",
    "EVAV_VERSION",
    "EvavInfo",
    "inspect_evav",
    "make_test_payload",
    "pack_evav",
    "sha256_hex",
    "validate_evav",
]
