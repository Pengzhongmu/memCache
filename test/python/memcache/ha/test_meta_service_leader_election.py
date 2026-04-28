#!/usr/bin/env python3

"""Unit tests for meta_service_leader_election."""

import importlib.util
import sys
import types
from datetime import datetime, timezone
from pathlib import Path
from types import SimpleNamespace
from unittest import TestCase
from unittest.mock import MagicMock, patch


def _make_fake_kubernetes_modules():
    class FakeConfigException(Exception):
        pass

    class FakeApiException(Exception):
        def __init__(self, status=None, *args, **kwargs):
            super().__init__(*args)
            self.status = status

    kubernetes_mod = types.ModuleType("kubernetes")
    client_mod = types.ModuleType("kubernetes.client")
    config_mod = types.ModuleType("kubernetes.config")
    config_exception_mod = types.ModuleType("kubernetes.config.config_exception")
    rest_mod = types.ModuleType("kubernetes.client.rest")

    config_exception_mod.ConfigException = FakeConfigException
    rest_mod.ApiException = FakeApiException

    config_mod.config_exception = config_exception_mod
    kubernetes_mod.client = client_mod
    kubernetes_mod.config = config_mod
    client_mod.rest = rest_mod

    fake_modules = {
        "kubernetes": kubernetes_mod,
        "kubernetes.client": client_mod,
        "kubernetes.config": config_mod,
        "kubernetes.config.config_exception": config_exception_mod,
        "kubernetes.client.rest": rest_mod,
    }

    return fake_modules, FakeConfigException, FakeApiException


def _load_target_module():
    repo_root = Path(__file__).resolve().parents[4]
    module_path = repo_root / "src/memcache/python/memcache_hybrid/meta_service_leader_election.py"
    spec = importlib.util.spec_from_file_location("meta_service_leader_election_under_test", module_path)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def _make_lease(holder_identity=None, renew_time=None, lease_duration_seconds=10, acquire_time=None):
    return SimpleNamespace(
        spec=SimpleNamespace(
            holder_identity=holder_identity,
            renew_time=renew_time,
            lease_duration_seconds=lease_duration_seconds,
            acquire_time=acquire_time,
        )
    )


FAKE_KUBERNETES_MODULES, FakeConfigException, FakeApiException = _make_fake_kubernetes_modules()

with patch.dict(sys.modules, FAKE_KUBERNETES_MODULES):
    with patch("ctypes.cdll.LoadLibrary", return_value=MagicMock(name="fake_memcache_lib")):
        module = _load_target_module()

module.logger = MagicMock()


class MetaServiceLeaderElectionTest(TestCase):
    def setUp(self):
        module.logger.reset_mock()
        self.coord_api = MagicMock()
        self.core_api = MagicMock()
        module.client.CoordinationV1Api = MagicMock(return_value=self.coord_api)
        module.client.CoreV1Api = MagicMock(return_value=self.core_api)
        module.config.load_incluster_config = MagicMock()
        module.config.load_kube_config = MagicMock()

    def _make_election(self, pod_name="pod-a", lease_name="lease-a", namespace="ns-a", retry_period=3):
        return module.MetaServiceLeaderElection(
            lease_name=lease_name,
            namespace=namespace,
            pod_name=pod_name,
            retry_period=retry_period,
        )

    def test_update_lease_succeeds_when_replace_succeeds(self):
        election = self._make_election(pod_name="pod-a")
        lease = _make_lease(holder_identity=None, renew_time=None, lease_duration_seconds=10)
        self.coord_api.read_namespaced_lease.return_value = lease

        result = election.update_lease()

        self.assertTrue(result)
        self.coord_api.replace_namespaced_lease.assert_called_once()
        self.assertEqual(lease.spec.holder_identity, "pod-a")

    def test_update_lease_retries_conflict_then_returns_false_for_other_holder(self):
        election = self._make_election(pod_name="pod-a")
        current_lease = _make_lease(holder_identity=None, renew_time=None, lease_duration_seconds=10)
        other_lease = _make_lease(
            holder_identity="pod-b",
            renew_time=datetime.now(timezone.utc),
            lease_duration_seconds=10,
        )
        self.coord_api.read_namespaced_lease.side_effect = [current_lease, other_lease]
        self.coord_api.replace_namespaced_lease.side_effect = [FakeApiException(status=409)]

        with patch.object(module.time, "sleep", return_value=None):
            result = election.update_lease()

        self.assertFalse(result)
        self.coord_api.replace_namespaced_lease.assert_called_once()
        module.logger.debug.assert_called()

    def test_retry_update_lease_logs_conflict_at_debug(self):
        election = self._make_election(pod_name="pod-a")
        lease = _make_lease(holder_identity=None, renew_time=None, lease_duration_seconds=10)
        self.coord_api.read_namespaced_lease.return_value = lease
        self.coord_api.replace_namespaced_lease.side_effect = FakeApiException(status=409)

        result = election._retry_update_lease(is_renew=False)

        self.assertEqual(result, 409)
        module.logger.debug.assert_called_once()
        module.logger.error.assert_not_called()

    def test_update_lease_logs_and_returns_false_on_non_conflict_api_exception(self):
        election = self._make_election(pod_name="pod-a")
        lease = _make_lease(holder_identity=None, renew_time=None, lease_duration_seconds=10)
        self.coord_api.read_namespaced_lease.return_value = lease
        self.coord_api.replace_namespaced_lease.side_effect = FakeApiException(status=500)

        result = election.update_lease()

        self.assertFalse(result)
        module.logger.error.assert_called()

    def test_constructor_raises_runtime_error_when_both_configs_fail(self):
        incluster_exc = FakeConfigException("incluster failed")
        kube_exc = FakeConfigException("kube failed")
        module.config.load_incluster_config.side_effect = incluster_exc
        module.config.load_kube_config.side_effect = kube_exc

        with self.assertRaises(RuntimeError) as ctx:
            self._make_election()

        self.assertIs(ctx.exception.__cause__, kube_exc)
        self.assertIs(ctx.exception.__cause__.__context__, incluster_exc)

    def test_update_pod_label_uses_merge_patch_body_without_reading_pod(self):
        election = self._make_election(pod_name="pod-a")

        election._update_pod_label({"role": "master"})

        self.core_api.patch_namespaced_pod.assert_called_once_with(
            name="pod-a",
            namespace="ns-a",
            body={"metadata": {"labels": {"role": "master"}}},
            content_type="application/merge-patch+json",
        )
        self.core_api.read_namespaced_pod.assert_not_called()

    def test_update_pod_label_falls_back_to_private_content_type_keyword(self):
        election = self._make_election(pod_name="pod-a")
        patch_calls = []

        def patch_namespaced_pod(**kwargs):
            patch_calls.append(kwargs)
            if "content_type" in kwargs:
                raise TypeError("unexpected keyword argument 'content_type'")

        self.core_api.patch_namespaced_pod.side_effect = patch_namespaced_pod

        election._update_pod_label({"role": "backup"})

        self.assertEqual(len(patch_calls), 2)
        self.assertEqual(patch_calls[0]["content_type"], "application/merge-patch+json")
        self.assertEqual(patch_calls[1]["_content_type"], "application/merge-patch+json")
        self.assertEqual(patch_calls[1]["body"], {"metadata": {"labels": {"role": "backup"}}})
        self.core_api.read_namespaced_pod.assert_not_called()


if __name__ == "__main__":
    import unittest

    unittest.main()
