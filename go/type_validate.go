package tlps

import "github.com/nathansandev/tlps/go/lexer"

// This file contains root-owned semantic comparison and view-copy helpers.
// Type inference and validation belong exclusively to go/resolver.

// unionDiscriminatorKey is the metadata key carried by discriminated union
// values to select their branch.
const unionDiscriminatorKey = "$type"

func shallowValue(v *valueRecord) *valueRecord {
	if v == nil {
		return nil
	}
	copy := *v
	copy.array = append([]*valueRecord(nil), v.array...)
	copy.objectKeys = append([]string(nil), v.objectKeys...)
	copy.absentFields = append([]string(nil), v.absentFields...)
	copy.unionPath = append([]string(nil), v.unionPath...)
	if v.suppliedFields != nil {
		copy.suppliedFields = make(map[string]bool, len(v.suppliedFields))
		for key, supplied := range v.suppliedFields {
			copy.suppliedFields[key] = supplied
		}
	}
	if v.defaultFields != nil {
		copy.defaultFields = make(map[string]*valueRecord, len(v.defaultFields))
		for key, value := range v.defaultFields {
			copy.defaultFields[key] = value
		}
	}
	if v.object != nil {
		copy.object = make(map[string]*valueRecord, len(v.object))
		for key, child := range v.object {
			copy.object[key] = child
		}
	}
	if v.keyPos != nil {
		copy.keyPos = make(map[string]lexer.Position, len(v.keyPos))
		for key, pos := range v.keyPos {
			copy.keyPos[key] = pos
		}
	}
	if v.keyQuoted != nil {
		copy.keyQuoted = make(map[string]bool, len(v.keyQuoted))
		for key, quoted := range v.keyQuoted {
			copy.keyQuoted[key] = quoted
		}
	}
	return &copy
}

func effectiveOptional(typ *Type) bool {
	for typ != nil && typ.kind == TypeAlias {
		typ = typ.underlying
	}
	return typ != nil && typ.kind == TypeOptional
}

func equalValueRecords(a, b *valueRecord) bool {
	if a == nil || b == nil {
		return a == b
	}
	if a.kind != b.kind {
		return false
	}
	switch a.kind {
	case valueNull:
		return true
	case valueString:
		return a.stringVal == b.stringVal
	case valueBool:
		return a.boolVal == b.boolVal
	case valueNumber:
		return a.numberVal.Equal(b.numberVal)
	case valueArray:
		if len(a.array) != len(b.array) {
			return false
		}
		for i := range a.array {
			if !equalValueRecords(a.array[i], b.array[i]) {
				return false
			}
		}
	case valueObject:
		if len(a.object) != len(b.object) {
			return false
		}
		for key, child := range a.object {
			if !equalValueRecords(child, b.object[key]) {
				return false
			}
		}
	}
	return true
}
