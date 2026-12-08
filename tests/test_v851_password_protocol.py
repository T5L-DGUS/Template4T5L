"""Execute password TLV transactions against the real protocol and password setter."""
import unittest


class PasswordProtocolTests(unittest.TestCase):
    def run_case(self, case):
        from test_v851_reset_firmware import ResetFirmwareTests
        ResetFirmwareTests.run_c_harness(self, case, harness='v851_password_harness.c')

    def test_password_change_and_exact_correlated_reply(self):
        self.run_case('valid')

    def test_malformed_password_fields_with_valid_id_reply_format_error(self):
        self.run_case('format')

    def test_uncorrelatable_requests_are_ignored(self):
        self.run_case('id')

    def test_outer_frame_and_mixed_segments_are_rejected_atomically(self):
        self.run_case('frame')

    def test_four_reply_slots_preserve_results_and_report_busy(self):
        self.run_case('queue')

    def test_password_reply_precedes_full_ordinary_transmit_queue(self):
        self.run_case('priority')

    def test_retries_are_idempotent_and_conflicting_id_is_rejected(self):
        self.run_case('replay')

    def test_factory_reset_reports_busy_and_clears_cached_result(self):
        self.run_case('reset')


if __name__ == '__main__':
    unittest.main()
