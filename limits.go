package tlps

// Limits bounds resource use while parsing and decoding untrusted TLPS input.
type Limits struct {
	MaxInputBytes   int64
	MaxDepth        int
	MaxDeclarations int
	MaxStructFields int
	MaxMapEntries   int
	MaxArrayEntries int
	MaxStringBytes  int
	MaxValueNodes   int
}

// DefaultLimits returns the standard safety limits for parsing and decoding.
func DefaultLimits() Limits {
	return Limits{
		MaxInputBytes:   10 << 20,
		MaxDepth:        128,
		MaxDeclarations: 10_000,
		MaxStructFields: 1_024,
		MaxMapEntries:   100_000,
		MaxArrayEntries: 100_000,
		MaxStringBytes:  1 << 20,
		MaxValueNodes:   1_000_000,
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
	if limits.MaxDeclarations <= 0 {
		limits.MaxDeclarations = defaults.MaxDeclarations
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
	return limits
}

func limitedReadSize(max int64) int64 {
	if max == int64(^uint64(0)>>1) {
		return max
	}
	return max + 1
}
