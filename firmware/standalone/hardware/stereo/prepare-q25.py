"""Provision the separate standalone test app and a one-frame workload."""
import json
import subprocess
import sys
from xml.etree import ElementTree as xml

from fixture import LAB_APP as app, adb, manifest

addresses = manifest(sys.argv[1])['addresses']


def run(*args, data=None):
    return subprocess.run([*adb(), *args], input=data, check=True, stdout=subprocess.PIPE, timeout=30).stdout


def write_document(document, path):
    write(path, xml.tostring(document, encoding="utf-8", xml_declaration=True))


def write(path, data):
    run("shell", "-T", f"run-as {app} sh -c 'cat > {path}'", data=data)


run("shell", "am", "force-stop", app)
run("shell", "run-as", app, "mkdir", "-p", "shared_prefs", "files")
for suffix in ("BLUETOOTH_SCAN", "BLUETOOTH_CONNECT", "POST_NOTIFICATIONS"):
    run("shell", "pm", "grant", app, "android.permission." + suffix)
prefs = xml.Element("map")
for name, value in {"onboarding.complete": "true", "onboarding.previewOnly": "false"}.items():
    xml.SubElement(prefs, "boolean", name=name, value=value)
for name, value in {"deviceAddress.right": addresses['right'],
                    "deviceAddress.left": addresses['left'], "deviceType": "g2",
                    "deviceIdentity.standaloneDisplayPair": f"{addresses['left']}/{addresses['right']}"}.items():
    xml.SubElement(prefs, "string", name=name).text = value
write_document(prefs, "shared_prefs/prefs.db.xml")
settings = xml.Element("map")
xml.SubElement(settings, "string", name="display.uiFont2").text = json.dumps(
    {"kind": "ttf", "file": "Hack-Regular.ttf", "size": 15})
xml.SubElement(settings, "string", name="display.screenTimeout").text = "never"
xml.SubElement(settings, "boolean", name="developer.suspendEvenHubWhenScreenOff", value="false")
xml.SubElement(settings, "string", name="notifications.newNotificationDisplay").text = "off"
write_document(settings, "shared_prefs/faceclaw_settings.xml")
write("files/standalone-display-lab", b"burst 1 1\n")
print("Prepared the standalone lab app using its own preferences.")
