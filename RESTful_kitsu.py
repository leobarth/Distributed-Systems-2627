import requests
import json

url = "https://kitsu.app/api/edge/anime"
params = {
    "filter[text]": "naruto",
}

while(url is not None):
    response = requests.get(url, params=params, timeout=10)
    response.raise_for_status()
    data = json.loads(response.text)

    for item in data.get("data", []):
        attributes = item.get("attributes", {})
        print(attributes.get("slug"), "| Rating:",
                attributes.get("averageRating"))
        synopsis = ((attributes.get("synopsis") or "").strip()
            or "None available.")
        print("Synopsis:", synopsis)
        print("="*20, "\n")
    url = data.get("links", {}).get("next")
    params = None

print("End of results.")
