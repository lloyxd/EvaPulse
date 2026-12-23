"""Shared protocol constants for EvaPulse Wi-Fi & BLE sync."""

BLE_DEVICE_NAME = "EvaPulse-Sync"
BLE_SERVICE_UUID = "e7a00001-5055-4c53-4500-000000000001"
BLE_CTRL_UUID = "e7a00002-5055-4c53-4500-000000000001"
BLE_DATA_UUID = "e7a00003-5055-4c53-4500-000000000001"

DEFAULT_WIFI_HOST = "192.168.4.1"
DEFAULT_BLE_CHUNK_BYTES = 240
DEFAULT_BLE_DELAY_MS = 10.0

EVAV_MAGIC = b"EVAV"
EVAV_VERSION = 1
EVAV_HEADER_SIZE = 16

IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png", ".webp", ".bmp"}
AUDIO_EXTENSIONS = {".mp3", ".m4a", ".wav", ".ogg", ".flac", ".aac"}
VIDEO_EXTENSIONS = {".mp4", ".mov", ".avi", ".mkv", ".gif", ".webm"}
