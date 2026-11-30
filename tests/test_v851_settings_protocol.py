"""Execute the production settings TLV parser and report path with mocked setters."""
import unittest


class SettingsProtocolTests(unittest.TestCase):
    def run_case(self, case):
        from test_v851_reset_firmware import ResetFirmwareTests

        ResetFirmwareTests.run_c_harness(self, case, harness='v851_settings_harness.c')

    def test_full_and_partial_settings_call_native_setters(self):
        self.run_case('controls')

    def test_invalid_settings_are_atomic_including_nested_fields(self):
        self.run_case('invalid')

    def test_whole_frame_validation_rejects_invalid_later_segments(self):
        self.run_case('frame')

    def test_report_wire_bytes_language_and_local_always_on_mode(self):
        self.run_case('report')

    def test_settings_scan_bit_and_complete_snapshot_order(self):
        self.run_case('snapshot')

    def test_pending_snapshot_does_not_block_valid_settings_updates(self):
        self.run_case('pending-snapshot')

    def test_explicit_request_reports_unchanged_settings_and_password_flag(self):
        self.run_case('explicit-report')

    def test_explicit_request_retries_after_transmit_queue_is_full(self):
        self.run_case('explicit-report-retry')

    def test_explicit_request_is_not_blocked_by_incomplete_snapshot(self):
        self.run_case('explicit-report-pending-full')


if __name__ == '__main__':
    unittest.main()
