package tlps

// Limits bounds resource use while parsing and decoding untrusted TLPS input.
type Limits struct {
	MaxInputBytes      int64
	MaxDepth           int
	MaxTypeDepth       int
	MaxTypeNodes       int
	MaxDeclarations    int
	MaxIdentifierBytes int
	MaxStructFields    int
	MaxMapEntries      int
	MaxArrayEntries    int
	MaxStringBytes     int
	MaxValueNodes      int
	MaxEnumMembers     int
	MaxUnionBranches   int
}

// DefaultLimits returns the standard safety limits for parsing and decoding.
func DefaultLimits() Limits {
	return Limits{
		MaxInputBytes:      10 << 20,
		MaxDepth:           128,
		MaxTypeDepth:       128,
		MaxTypeNodes:       100_000,
		MaxDeclarations:    10_000,
		MaxIdentifierBytes: 1 << 20,
		MaxStructFields:    1_024,
		MaxMapEntries:      100_000,
		MaxArrayEntries:    100_000,
		MaxStringBytes:     1 << 20,
		MaxValueNodes:      1_000_000,
		MaxEnumMembers:     10_000,
		MaxUnionBranches:   1_024,
	}
}

func normalizeLimits(limits Limits) Limits {
	defaults := DefaultLimits()
	if limits.MaxInputBytes <= 0 {
		limits.MaxInputBytes = defaults.MaxInputBytes
	}
	if limits.MaxDepth <= 0 {
		limits.MaxDepth = defaults.MaxDepth
	}
	if limits.MaxTypeDepth <= 0 {
		limits.MaxTypeDepth = defaults.MaxTypeDepth
	}
	if limits.MaxTypeNodes <= 0 {
		limits.MaxTypeNodes = defaults.MaxTypeNodes
	}
	if limits.MaxDeclarations <= 0 {
		limits.MaxDeclarations = defaults.MaxDeclarations
	}
	if limits.MaxIdentifierBytes <= 0 {
		limits.MaxIdentifierBytes = defaults.MaxIdentifierBytes
	}
	if limits.MaxStructFields <= 0 {
		limits.MaxStructFields = defaults.MaxStructFields
	}
	if limits.MaxMapEntries <= 0 {
		limits.MaxMapEntries = defaults.MaxMapEntries
	}
	if limits.MaxArrayEntries <= 0 {
		limits.MaxArrayEntries = defaults.MaxArrayEntries
	}
	if limits.MaxStringBytes <= 0 {
		limits.MaxStringBytes = defaults.MaxStringBytes
	}
	if limits.MaxValueNodes <= 0 {
		limits.MaxValueNodes = defaults.MaxValueNodes
	}
	if limits.MaxEnumMembers <= 0 {
		limits.MaxEnumMembers = defaults.MaxEnumMembers
	}
	if limits.MaxUnionBranches <= 0 {
		limits.MaxUnionBranches = defaults.MaxUnionBranches
	}
	return limits
}

func limitedReadSize(max int64) int64 {
	if max == int64(^uint64(0)>>1) {
		return max
	}
	return max + 1
}
