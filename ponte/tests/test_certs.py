import ipaddress
import json
import stat

import pytest
from cryptography import x509
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec

from bridge_openbot import certs


def _mode(p):
    return stat.S_IMODE(p.stat().st_mode)


def test_ca_key_mode_0600(tmp_path):
    _, key = certs.ensure_ca(tmp_path)
    assert _mode(key) == 0o600


def test_ensure_ca_idempotent(tmp_path):
    pem1, _ = certs.ensure_ca(tmp_path)
    fp1 = x509.load_pem_x509_certificate(pem1.read_bytes()).fingerprint(hashes.SHA256())
    pem2, _ = certs.ensure_ca(tmp_path)
    fp2 = x509.load_pem_x509_certificate(pem2.read_bytes()).fingerprint(hashes.SHA256())
    assert fp1 == fp2


def test_config_token_stable_and_0600(tmp_path):
    c1 = certs.ensure_config(tmp_path)
    c2 = certs.ensure_config(tmp_path)
    assert c1 == c2
    assert c1["vm_id"] == "openbot-local"
    assert len(c1["token"]) >= 40
    path = tmp_path / "config.json"
    assert json.loads(path.read_text()) == c1
    assert _mode(path) == 0o600


def test_server_cert_has_ip_and_dns_san(tmp_path):
    certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["192.0.2.8"], ["openbot-bridge.local"])
    c = x509.load_pem_x509_certificate(crt.read_bytes())
    san = c.extensions.get_extension_for_class(x509.SubjectAlternativeName).value
    assert ipaddress.ip_address("192.0.2.8") in san.get_values_for_type(x509.IPAddress)
    assert "openbot-bridge.local" in san.get_values_for_type(x509.DNSName)
    eku = c.extensions.get_extension_for_class(x509.ExtendedKeyUsage).value
    assert x509.oid.ExtendedKeyUsageOID.SERVER_AUTH in eku
    assert _mode(key) == 0o600


def test_server_cert_chains_to_ca(tmp_path):
    ca_pem, _ = certs.ensure_ca(tmp_path)
    crt, _ = certs.issue_server_cert(tmp_path, ["10.0.0.2"], ["openbot-bridge.local"])
    ca = x509.load_pem_x509_certificate(ca_pem.read_bytes())
    leaf = x509.load_pem_x509_certificate(crt.read_bytes())
    assert leaf.issuer == ca.subject
    ca.public_key().verify(leaf.signature, leaf.tbs_certificate_bytes, ec.ECDSA(leaf.signature_hash_algorithm))


def test_rejects_ip_not_in_san(tmp_path):
    certs.ensure_ca(tmp_path)
    crt, _ = certs.issue_server_cert(tmp_path, ["192.0.2.8"], ["openbot-bridge.local"])
    certs.assert_host_in_san(crt, "192.0.2.8")
    with pytest.raises(certs.CertMismatch):
        certs.assert_host_in_san(crt, "192.0.2.9")


def test_serve_accepts_dns_host(tmp_path):
    certs.ensure_ca(tmp_path)
    crt, _ = certs.issue_server_cert(tmp_path, ["203.0.113.10"], ["desk.example.com"])
    certs.assert_host_in_san(crt, "desk.example.com")
    certs.assert_host_in_san(crt, "203.0.113.10")
    with pytest.raises(certs.CertMismatch):
        certs.assert_host_in_san(crt, "other.example.com")
    with pytest.raises(certs.CertMismatch):
        certs.assert_host_in_san(crt, "10.0.0.1")
