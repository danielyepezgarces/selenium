import xml.etree.ElementTree as ET
import re

tree = ET.parse(r"C:\thorium\selenium_v3_polished.svg")
root = tree.getroot()
paths = root.findall(".//{http://www.w3.org/2000/svg}path") or root.findall(".//path")

print(f"Total paths in SVG: {len(paths)}")
for i, p in enumerate(paths):
    fill = p.attrib.get("fill", "#000000")
    transform = p.attrib.get("transform", "")
    d = p.attrib.get("d", "")
    print(f"Path {i}: fill={fill}, transform={transform}, len(d)={len(d)}")
