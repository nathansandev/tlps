package tlps

// Declaration records are materialized from resolver DTOs in resolve.go. This
// file remains the root declaration boundary for the public immutable views;
// syntax parsing and semantic validation are owned by the layered stages.

func isReservedTypeName(name string) bool {
	return BuiltinType(name) != nil || name == "array" || name == "map" || name == "tuple" || name == "optional"
}
