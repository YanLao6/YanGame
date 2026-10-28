"""Protocol checks for the local Gameplay team entry point."""

import unittest
from unittest import mock

import gameplay_team as workflow


def message(sender, recipient, body="task"):
    return {"sender": sender, "recipient": recipient, "body": body, "status": "delivered"}


class GameplayWorkflowTests(unittest.TestCase):
    def test_three_review_requests_cover_two_revisions(self):
        transcript = [message("Coordinator", "Gameplay")]
        for _ in range(3):
            transcript.append(message("Gameplay", "Review"))
            transcript.append(message("Review", "Gameplay", "REVIEW_RESULT: FINDINGS\nEvidence"))
        workflow.validate_review_cycle(transcript)

    def test_pass_ends_after_initial_review(self):
        workflow.validate_review_cycle([
            message("Coordinator", "Gameplay"),
            message("Gameplay", "Review"),
            message("Review", "Gameplay", "REVIEW_RESULT: PASS"),
        ])

    def test_incomplete_or_extra_rounds_fail(self):
        scenarios = [
            [message("Coordinator", "Gameplay"), message("Gameplay", "Review")],
            [message("Coordinator", "Gameplay"), message("Gameplay", "Review"),
             message("Review", "Gameplay", "REVIEW_RESULT: FINDINGS")],
            [message("Coordinator", "Gameplay")] + [item for _ in range(4) for item in
                (message("Gameplay", "Review"), message("Review", "Gameplay", "REVIEW_RESULT: FINDINGS"))],
        ]
        for transcript in scenarios:
            with self.subTest(length=len(transcript)), self.assertRaises(RuntimeError):
                workflow.validate_review_cycle(transcript)

    def test_development_sessions_receive_write_sandbox(self):
        params = {"cwd": str(workflow.PROJECT / "Agents" / "Gameplay"), "sandbox": "read-only"}
        with mock.patch.object(workflow, "original_request", return_value={}) as send:
            workflow.request(object(), "thread/start", params)
        self.assertEqual(send.call_args.args[2]["sandbox"], "danger-full-access")
        self.assertEqual(params["sandbox"], "read-only")


if __name__ == "__main__":
    unittest.main()
