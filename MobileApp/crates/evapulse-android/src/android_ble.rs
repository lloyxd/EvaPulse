//! Android [`BleTransport`] backed by `BleGattBridge` on `EvaPulseActivity`.

use evapulse_core::ble::BleTransport;
use evapulse_core::esp32::Esp32Error;
use jni::objects::JValue;
use jni::sys::{jboolean, jlong};

use crate::jni_bridge;

/// JNI GATT transport used by [`evapulse_core::controller::AppController`] on device.
pub struct AndroidBleTransport;

impl AndroidBleTransport {
    pub fn new() -> Self {
        Self
    }
}

impl Default for AndroidBleTransport {
    fn default() -> Self {
        Self::new()
    }
}

fn ble_err(message: impl Into<String>) -> Esp32Error {
    Esp32Error::Offline(message.into())
}

impl BleTransport for AndroidBleTransport {
    fn connect(&self, timeout_ms: u64) -> Result<(), Esp32Error> {
        jni_bridge::with_activity(|env, activity| {
            let value = env
                .call_method(
                    activity,
                    "bleConnect",
                    "(J)Ljava/lang/String;",
                    &[JValue::Long(timeout_ms as jlong)],
                )
                .map_err(|err| format!("bleConnect failed: {err}"))?
                .l()
                .map_err(|err| format!("bleConnect did not return a string: {err}"))?;
            if value.is_null() {
                return Ok(());
            }
            let text = String::from(
                env.get_string(&value.into())
                    .map_err(|err| format!("bleConnect string failed: {err}"))?,
            );
            if text.is_empty() {
                Ok(())
            } else {
                Err(text)
            }
        })
        .map_err(ble_err)
    }

    fn disconnect(&self) {
        let _ = jni_bridge::call_void("bleDisconnect", "()V", &[]);
    }

    fn write_ctrl(&self, data: &[u8]) -> Result<(), Esp32Error> {
        jni_bridge::with_activity(|env, activity| {
            let array = jni_bridge::new_bytes(env, data)?;
            let value = env
                .call_method(
                    activity,
                    "bleWriteCtrl",
                    "([B)Ljava/lang/String;",
                    &[JValue::Object(&array)],
                )
                .map_err(|err| format!("bleWriteCtrl failed: {err}"))?
                .l()
                .map_err(|err| format!("bleWriteCtrl did not return a string: {err}"))?;
            if value.is_null() {
                return Ok(());
            }
            let text = String::from(
                env.get_string(&value.into())
                    .map_err(|err| format!("bleWriteCtrl string failed: {err}"))?,
            );
            if text.is_empty() {
                Ok(())
            } else {
                Err(text)
            }
        })
        .map_err(|err| Esp32Error::Protocol(err))
    }

    fn write_data(&self, data: &[u8], with_response: bool) -> Result<(), Esp32Error> {
        jni_bridge::with_activity(|env, activity| {
            let array = jni_bridge::new_bytes(env, data)?;
            let value = env
                .call_method(
                    activity,
                    "bleWriteData",
                    "([BZ)Ljava/lang/String;",
                    &[
                        JValue::Object(&array),
                        JValue::Bool(with_response as jboolean),
                    ],
                )
                .map_err(|err| format!("bleWriteData failed: {err}"))?
                .l()
                .map_err(|err| format!("bleWriteData did not return a string: {err}"))?;
            if value.is_null() {
                return Ok(());
            }
            let text = String::from(
                env.get_string(&value.into())
                    .map_err(|err| format!("bleWriteData string failed: {err}"))?,
            );
            if text.is_empty() {
                Ok(())
            } else {
                Err(text)
            }
        })
        .map_err(|err| Esp32Error::Protocol(err))
    }

    fn recv_notify(&self, timeout_ms: u64) -> Result<String, Esp32Error> {
        jni_bridge::with_activity(|env, activity| {
            let value = env
                .call_method(
                    activity,
                    "bleRecvNotify",
                    "(J)Ljava/lang/String;",
                    &[JValue::Long(timeout_ms as jlong)],
                )
                .map_err(|err| format!("bleRecvNotify failed: {err}"))?
                .l()
                .map_err(|err| format!("bleRecvNotify did not return a string: {err}"))?;
            if value.is_null() {
                return Err("BLE notify timed out".into());
            }
            env.get_string(&value.into())
                .map(String::from)
                .map_err(|err| format!("bleRecvNotify string failed: {err}"))
        })
        .map_err(ble_err)
    }

    fn try_recv_notify(&self) -> Option<String> {
        jni_bridge::call_optional_string("bleTryRecvNotify", "()Ljava/lang/String;", &[])
            .ok()
            .flatten()
    }
}
