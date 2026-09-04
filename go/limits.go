package tlps

// Limits bounds resource use while parsing and decoding untrusted TLPS input.
type Limits struct {
	MaxInputBytes         int64
	MaxOutputBytes        int64
	MaxTokens             int
	MaxDepth              int
	MaxTypeDepth          int
	MaxTypeNodes          int
	MaxDeclarations       int
	MaxIdentifierBytes    int
	MaxStructFields       int
	MaxMapEntries         int
	MaxArrayEntries       int
	MaxStringBytes        int
	MaxKeyBytes           int64
	MaxValueNodes         int
	MaxEnumMembers        int
	MaxUnionBranches      int
	MaxTotalStructFields  int
	MaxTotalEnumMembers   int
	MaxTotalUnionBranches int
	MaxTotalArrayEntries  int
	MaxTotalMapEntries    int
	MaxConstReferenceWork int
	MaxValidationWork     int
	MaxUnionWork          int
	MaxDiagnostics        int
	MaxRelatedSpans       int
	MaxConversionNodes    int
	MaxNumberDigits       int
	MaxNumberExponent     int64

	// The following aliases make the budget vocabulary explicit for callers
	// that use the shorter names. When set, they are normalized into the
	// corresponding canonical fields above.
	MaxReferenceWork     int
	MaxDiagnosticRecords int
}

// DefaultLimits returns the standard safety limits for parsing and decoding.
func DefaultLimits() Limits {
	return Limits{
		MaxInputBytes:         10 << 20,
		MaxOutputBytes:        10 << 20,
		MaxTokens:             2_000_000,
		MaxDepth:              128,
		MaxTypeDepth:          128,
		MaxTypeNodes:          100_000,
		MaxDeclarations:       10_000,
		MaxIdentifierBytes:    1 << 20,
		MaxStructFields:       1_024,
		MaxMapEntries:         100_000,
		MaxArrayEntries:       100_000,
		MaxStringBytes:        1 << 20,
		MaxKeyBytes:           10 << 20,
		MaxValueNodes:         1_000_000,
		MaxEnumMembers:        10_000,
		MaxUnionBranches:      1_024,
		MaxTotalStructFields:  100_000,
		MaxTotalEnumMembers:   100_000,
		MaxTotalUnionBranches: 100_000,
		MaxTotalArrayEntries:  1_000_000,
		MaxTotalMapEntries:    1_000_000,
		MaxConstReferenceWork: 1_000_000,
		MaxValidationWork:     10_000_000,
		MaxUnionWork:          10_000_000,
		MaxDiagnostics:        128,
		MaxRelatedSpans:       256,
		MaxConversionNodes:    1_000_000,
		MaxNumberDigits:       1_000_000,
		MaxNumberExponent:     1_000_000,
	}
}

func normalizeLimits(limits Limits) Limits {
	defaults := DefaultLimits()
	if limits.MaxInputBytes <= 0 {
		limits.MaxInputBytes = defaults.MaxInputBytes
	}
	if limits.MaxOutputBytes <= 0 {
		limits.MaxOutputBytes = defaults.MaxOutputBytes
	}
	if limits.MaxTokens <= 0 {
		limits.MaxTokens = defaults.MaxTokens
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
	if limits.MaxKeyBytes <= 0 {
		limits.MaxKeyBytes = defaults.MaxKeyBytes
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
	if limits.MaxTotalStructFields <= 0 {
		limits.MaxTotalStructFields = defaults.MaxTotalStructFields
	}
	if limits.MaxTotalEnumMembers <= 0 {
		limits.MaxTotalEnumMembers = defaults.MaxTotalEnumMembers
	}
	if limits.MaxTotalUnionBranches <= 0 {
		limits.MaxTotalUnionBranches = defaults.MaxTotalUnionBranches
	}
	if limits.MaxTotalArrayEntries <= 0 {
		limits.MaxTotalArrayEntries = defaults.MaxTotalArrayEntries
	}
	if limits.MaxTotalMapEntries <= 0 {
		limits.MaxTotalMapEntries = defaults.MaxTotalMapEntries
	}
	if limits.MaxConstReferenceWork <= 0 {
		if limits.MaxReferenceWork > 0 {
			limits.MaxConstReferenceWork = limits.MaxReferenceWork
		} else {
			limits.MaxConstReferenceWork = defaults.MaxConstReferenceWork
		}
	}
	limits.MaxReferenceWork = limits.MaxConstReferenceWork
	if limits.MaxValidationWork <= 0 {
		limits.MaxValidationWork = defaults.MaxValidationWork
	}
	if limits.MaxUnionWork <= 0 {
		limits.MaxUnionWork = defaults.MaxUnionWork
	}
	if limits.MaxDiagnostics <= 0 {
		if limits.MaxDiagnosticRecords > 0 {
			limits.MaxDiagnostics = limits.MaxDiagnosticRecords
		} else {
			limits.MaxDiagnostics = defaults.MaxDiagnostics
		}
	}
	limits.MaxDiagnosticRecords = limits.MaxDiagnostics
	if limits.MaxRelatedSpans <= 0 {
		limits.MaxRelatedSpans = defaults.MaxRelatedSpans
	}
	if limits.MaxConversionNodes <= 0 {
		limits.MaxConversionNodes = defaults.MaxConversionNodes
	}
	if limits.MaxNumberDigits <= 0 {
		limits.MaxNumberDigits = defaults.MaxNumberDigits
	}
	if limits.MaxNumberExponent <= 0 {
		limits.MaxNumberExponent = defaults.MaxNumberExponent
	}
	return limits
}

func limitedReadSize(max int64) int64 {
	if max == int64(^uint64(0)>>1) {
		return max
	}
	return max + 1
}
