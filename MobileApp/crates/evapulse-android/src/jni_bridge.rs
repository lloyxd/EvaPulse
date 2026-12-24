//! JNI helpers that call Kotlin methods on `EvaPulseActivity`.

use std::path::PathBuf;
use std::sync::OnceLock;

use android_activity::AndroidApp;
use jni::objects::{GlobalRef, JObject, JString, JValue};
use jni::{JNIEnv, JavaVM};

static BRIDGE: OnceLock<JniBridge> = OnceLock::new();

struct JniBridge {
    vm: JavaVM,
    activity: GlobalRef,
}

/// Capture the Java VM and NativeActivity instance from `AndroidApp`.
pub fn init(app: AndroidApp) {
    let vm_ptr = app.vm_as_ptr();
    let activity_ptr = app.activity_as_ptr();
    let vm = unsafe { JavaVM::from_raw(vm_ptr as *mut _) }
        .unwrap_or_else(|err| panic!("invalid Android JavaVM pointer: {err}"));
    let activity = {
        let env = vm
            .attach_current_thread()
            .unwrap_or_else(|err| panic!("failed to attach JNI thread: {err}"));
        let local = unsafe { JObject::from_raw(activity_ptr as *mut _) };
        env.new_global_ref(local)
            .unwrap_or_else(|err| panic!("failed to keep EvaPulseActivity global ref: {err}"))
    };
    let _ = BRIDGE.set(JniBridge { vm, activity });
}

fn bridge() -> &'static JniBridge {
    BRIDGE
        .get()
        .expect("jni_bridge::init must run before Android JNI calls")
}

fn with_env<T>(f: impl FnOnce(&mut JNIEnv, &JObject) -> Result<T, String>) -> Result<T, String> {
    let bridge = bridge();
    let mut env = bridge
        .vm
        .attach_current_thread()
        .map_err(|err| format!("JNI attach failed: {err}"))?;
    let result = f(&mut env, bridge.activity.as_obj());
    if env.exception_check().unwrap_or(false) {
        let _ = env.exception_describe();
        let _ = env.exception_clear();
        if result.is_ok() {
            return Err("Java exception in EvaPulseActivity".into());
        }
    }
    result
}

fn jstring_to_rust(env: &mut JNIEnv, value: JObject) -> Result<Option<String>, String> {
    if value.is_null() {
        return Ok(None);
    }
    let jstr = JString::from(value);
    env.get_string(&jstr)
        .map(|s| Some(String::from(s)))
        .map_err(|err| format!("JNI string conversion failed: {err}"))
}

fn call_string_method(name: &str, sig: &str) -> Result<String, String> {
    with_env(|env, activity| {
        let value = env
            .call_method(activity, name, sig, &[])
            .map_err(|err| format!("{name} failed: {err}"))?
            .l()
            .map_err(|err| format!("{name} did not return an object: {err}"))?;
        jstring_to_rust(env, value)?.ok_or_else(|| format!("{name} returned null"))
    })
}

/// App-private `filesDir` used as the controller data directory.
pub fn get_files_dir() -> PathBuf {
    call_string_method("getFilesDirPath", "()Ljava/lang/String;")
        .map(PathBuf::from)
        .unwrap_or_else(|_| PathBuf::from("/data/data/com.evapulse.companion/files"))
}

/// App-private `cacheDir` used for SAF copies and temporary media.
pub fn get_cache_dir() -> PathBuf {
    call_string_method("getCacheDirPath", "()Ljava/lang/String;")
        .map(PathBuf::from)
        .unwrap_or_else(|_| PathBuf::from("/data/data/com.evapulse.companion/cache"))
}

/// Status-bar and navigation-bar insets in density-independent pixels.
pub fn get_system_insets_dp() -> (f32, f32) {
    with_env(|env, activity| {
        let array = env
            .call_method(activity, "getSystemInsetsDp", "()[F", &[])
            .map_err(|err| format!("getSystemInsetsDp failed: {err}"))?
            .l()
            .map_err(|err| format!("getSystemInsetsDp did not return float[]: {err}"))?;
        if array.is_null() {
            return Ok((24.0, 0.0));
        }
        let jarray = jni::objects::JFloatArray::from(array);
        let len = env
            .get_array_length(&jarray)
            .map_err(|err| format!("inset array length failed: {err}"))?;
        if len < 2 {
            return Ok((24.0, 0.0));
        }
        let mut buf = [0.0f32; 2];
        env.get_float_array_region(&jarray, 0, &mut buf)
            .map_err(|err| format!("inset array read failed: {err}"))?;
        Ok((buf[0].max(0.0), buf[1].max(0.0)))
    })
    .unwrap_or((24.0, 0.0))
}

/// Launch SAF `ACTION_OPEN_DOCUMENT` and block the worker until pick/cancel.
pub fn pick_file(mime_filter: &str) -> Result<Option<PathBuf>, String> {
    with_env(|env, activity| {
        let filter = env
            .new_string(mime_filter)
            .map_err(|err| format!("mime filter alloc failed: {err}"))?;
        let value = env
            .call_method(
                activity,
                "pickFile",
                "(Ljava/lang/String;)Ljava/lang/String;",
                &[JValue::Object(&filter)],
            )
            .map_err(|err| format!("pickFile failed: {err}"))?
            .l()
            .map_err(|err| format!("pickFile did not return a string: {err}"))?;
        Ok(jstring_to_rust(env, value)?.map(PathBuf::from))
    })
}

/// Resolve `evapulse.local` (or another hostname) to an IPv4 address.
pub fn resolve_mdns(hostname: &str) -> Option<String> {
    with_env(|env, activity| {
        let host = env
            .new_string(hostname)
            .map_err(|err| format!("hostname alloc failed: {err}"))?;
        let value = env
            .call_method(
                activity,
                "resolveMdns",
                "(Ljava/lang/String;)Ljava/lang/String;",
                &[JValue::Object(&host)],
            )
            .map_err(|err| format!("resolveMdns failed: {err}"))?
            .l()
            .map_err(|err| format!("resolveMdns did not return a string: {err}"))?;
        jstring_to_rust(env, value)
    })
    .ok()
    .flatten()
}

pub fn call_void(name: &str, sig: &str, args: &[JValue]) -> Result<(), String> {
    with_env(|env, activity| {
        env.call_method(activity, name, sig, args)
            .map_err(|err| format!("{name} failed: {err}"))?;
        Ok(())
    })
}

pub fn call_optional_string(name: &str, sig: &str, args: &[JValue]) -> Result<Option<String>, String> {
    with_env(|env, activity| {
        let value = env
            .call_method(activity, name, sig, args)
            .map_err(|err| format!("{name} failed: {err}"))?
            .l()
            .map_err(|err| format!("{name} did not return a string: {err}"))?;
        jstring_to_rust(env, value)
    })
}

#[allow(dead_code)]
pub fn call_string(name: &str, sig: &str, args: &[JValue]) -> Result<String, String> {
    call_optional_string(name, sig, args)?.ok_or_else(|| format!("{name} returned null"))
}

#[allow(dead_code)]
pub fn call_bytes(name: &str, sig: &str, args: &[JValue]) -> Result<Vec<u8>, String> {
    with_env(|env, activity| {
        let value = env
            .call_method(activity, name, sig, args)
            .map_err(|err| format!("{name} failed: {err}"))?
            .l()
            .map_err(|err| format!("{name} did not return a byte array: {err}"))?;
        if value.is_null() {
            return Err(format!("{name} returned null"));
        }
        let array = jni::objects::JByteArray::from(value);
        env.convert_byte_array(&array)
            .map_err(|err| format!("{name} byte array copy failed: {err}"))
    })
}

pub fn new_string<'a>(env: &mut JNIEnv<'a>, value: &str) -> Result<JString<'a>, String> {
    env.new_string(value)
        .map_err(|err| format!("JNI string alloc failed: {err}"))
}

pub fn new_bytes<'a>(env: &mut JNIEnv<'a>, value: &[u8]) -> Result<jni::objects::JByteArray<'a>, String> {
    env.byte_array_from_slice(value)
        .map_err(|err| format!("JNI byte array alloc failed: {err}"))
}

/// Run a closure with an attached JNIEnv and the activity object.
pub fn with_activity<T>(
    f: impl FnOnce(&mut JNIEnv, &JObject) -> Result<T, String>,
) -> Result<T, String> {
    with_env(f)
}
