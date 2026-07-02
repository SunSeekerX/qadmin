package middleware

func checkAccess(required, owned []string, logical string) bool {
	ownedSet := make(map[string]bool, len(owned))
	for _, o := range owned {
		ownedSet[o] = true
	}

	if logical == "AND" {
		for _, r := range required {
			if !ownedSet[r] {
				return false
			}
		}
		return true
	}

	// OR
	for _, r := range required {
		if ownedSet[r] {
			return true
		}
	}
	return false
}
