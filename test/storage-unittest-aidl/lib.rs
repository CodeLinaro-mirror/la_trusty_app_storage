#![feature(cfg_version)]
// C string literals were stabilized in Rust 1.77
#![cfg_attr(not(version("1.77")), feature(c_str_literals))]

#[cfg(test)]
mod unittests;

#[cfg(test)]
mod storage_tests {
    use crate::define_tests_for;
    use android_hardware_security_see_storage::aidl::android::hardware::security::see::storage::{
        Availability::Availability, Filesystem::Filesystem, ISecureStorage::ISecureStorage,
        IStorageSession::IStorageSession, Integrity::Integrity,
    };
    use binder::{Status, StatusCode, Strong};
    use service_manager::wait_for_interface;
    use test::assert_ok;

    //This line is needed in order to run the unit tests in Trusty
    test::init!();

    fn connect() -> Result<Strong<dyn ISecureStorage>, StatusCode> {
        const STORAGE_SERVICE_NAME: &str =
            "android.hardware.security.see.storage.ISecureStorage/default";
        wait_for_interface(STORAGE_SERVICE_NAME)
    }

    fn start_session(properties: &Filesystem) -> Result<Strong<dyn IStorageSession>, Status> {
        connect()?.startSession(properties)
    }

    #[test]
    fn ping() {
        use binder::IBinder as _;

        let secure_storage = assert_ok!(connect());
        assert_ok!(secure_storage.as_binder().ping_binder());
    }

    const TP: &'static Filesystem = &Filesystem {
        integrity: Integrity::TAMPER_PROOF_AT_REST,
        availability: Availability::AFTER_USERDATA,
        persistent: true,
    };
    const TDEA: &'static Filesystem = &Filesystem {
        integrity: Integrity::TAMPER_DETECT,
        availability: Availability::BEFORE_USERDATA,
        persistent: true,
    };
    const TDP: &'static Filesystem = &Filesystem {
        integrity: Integrity::TAMPER_DETECT,
        availability: Availability::AFTER_USERDATA,
        persistent: true,
    };
    const TD: &'static Filesystem = &Filesystem {
        integrity: Integrity::TAMPER_DETECT,
        availability: Availability::AFTER_USERDATA,
        persistent: false,
    };

    define_tests_for!(tp, TP);
    define_tests_for!(tdea, TDEA);
    #[cfg(feature = "early_tdp")]
    define_tests_for!(tdp, TDP);

    cfg_if::cfg_if! {
        if #[cfg(feature = "has_ns")] {
            #[cfg(not(feature = "early_tdp"))]
            define_tests_for!(tdp, TDP);
            define_tests_for!(td, TD);
        } else {
            use crate::test_absence_for;
            #[cfg(not(feature = "early_tdp"))]
            test_absence_for!(tdp, TDP);
            test_absence_for!(td, TD);
        }
    }

    #[macro_export]
    macro_rules! define_tests_for {
        ($mod_name:ident, $file_properties:ident) => {
            mod $mod_name {
                use super::$file_properties;
                use test::assert_ok;
                use $crate::{storage_tests::start_session, unittests};

                #[test]
                fn create_delete() {
                    let ss = assert_ok!(start_session($file_properties));
                    unittests::create_delete(&*ss);
                }
                #[test]
                fn create_move_delete() {
                    let ss = assert_ok!(start_session($file_properties));
                    unittests::create_move_delete(&*ss);
                }
                #[test]
                fn file_list() {
                    let ss = assert_ok!(start_session($file_properties));
                    unittests::file_list(&*ss);
                }
                #[test]
                fn write_read_sequential() {
                    let ss = assert_ok!(start_session($file_properties));
                    unittests::write_read_sequential(&*ss);
                }
            }
        };
    }

    #[macro_export]
    macro_rules! test_absence_for {
        ($mod_name:ident, $file_properties:ident) => {
            mod $mod_name {
                use super::$file_properties;
                use binder::{ExceptionCode, StatusCode};
                use test::{assert_eq, fail};
                use $crate::storage_tests::start_session;

                #[test]
                fn session_fails() {
                    let ss = start_session($file_properties);
                    // TODO(b/459250371): Use assert_err!
                    let Err(e) = ss else {
                        fail!(
                            "Started storage session for {} ({:?}), but it shouldn't be connected.",
                            core::stringify!($file_properties),
                            $file_properties
                        )
                    };
                    assert_eq!(e.exception_code(), ExceptionCode::TRANSACTION_FAILED);
                    assert_eq!(e.transaction_error(), StatusCode::WOULD_BLOCK);
                }
            }
        };
    }
}
