#![feature(cfg_version)]
// C string literals were stabilized in Rust 1.77
#![cfg_attr(not(version("1.77")), feature(c_str_literals))]

#[cfg(test)]
mod unittests;

#[cfg(test)]
mod storage_tests {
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

    #[cfg(feature = "trusty_extension_filesystems")]
    mod tp {
        use super::*;

        const TP: &'static Filesystem = &Filesystem {
            integrity: Integrity::TAMPER_PROOF_AT_REST,
            availability: Availability::AFTER_USERDATA,
            persistent: true,
        };

        crate::define_tests_or_test_absence_for!(TP, #[cfg(feature = "has_tp")]);
    }

    #[cfg(feature = "trusty_extension_filesystems")]
    mod tdea {
        use super::*;

        const TDEA: &'static Filesystem = &Filesystem {
            integrity: Integrity::TAMPER_DETECT,
            availability: Availability::BEFORE_USERDATA,
            persistent: true,
        };

        crate::define_tests_for!(TDEA);
    }

    mod tdp {
        use super::*;

        const TDP: &'static Filesystem = &Filesystem {
            integrity: Integrity::TAMPER_DETECT,
            availability: Availability::AFTER_USERDATA,
            persistent: true,
        };

        crate::define_tests_or_test_absence_for!(TDP, #[cfg(any(feature = "early_tdp",
                                                          feature = "has_ns"))]);
    }

    mod td {
        use super::*;

        const TD: &'static Filesystem = &Filesystem {
            integrity: Integrity::TAMPER_DETECT,
            availability: Availability::AFTER_USERDATA,
            persistent: false,
        };

        crate::define_tests_or_test_absence_for!(TD, #[cfg(feature = "has_ns")]);
    }

    #[macro_export]
    macro_rules! define_tests_for {
        ($file_properties:ident) => {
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
        };
    }

    #[macro_export]
    macro_rules! test_absence_for {
        ($file_properties:ident) => {
            use binder::{ExceptionCode, StatusCode};
            use test::{assert_eq, assert_err};
            use $crate::storage_tests::start_session;

            #[test]
            fn session_fails() {
                let e = assert_err!(
                    start_session($file_properties),
                    "{} ({:?}) shouldn't be connected.",
                    core::stringify!($file_properties),
                    $file_properties
                );
                assert_eq!(e.exception_code(), ExceptionCode::TRANSACTION_FAILED);
                assert_eq!(e.transaction_error(), StatusCode::WOULD_BLOCK);
            }
        };
    }

    #[macro_export]
    macro_rules! define_tests_or_test_absence_for {
        ($file_properties:ident, #[cfg($($has_feature:tt)+)] ) => {
            cfg_if::cfg_if! {
                if #[cfg($($has_feature)+)] {
                    $crate::define_tests_for!($file_properties);
                } else {
                    $crate::test_absence_for!($file_properties);
                }
            }
        };
    }
}
