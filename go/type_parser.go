package tlps

import "fmt"

// ParseType parses a standalone portable type expression containing only
// builtin and composite types. Named types require a document namespace and
// are resolved by schema declarations instead.
//
// The wrapper declaration is transient. The same lexer, CST parser, AST
// builder, resolver, and root materializer used by document parsing validates
// the expression, while only the resolved right-hand-side type is returned.
func ParseType(expression string) (*Type, error) {
	source := []byte("type __tlps_type = " + expression + ";")
	document, err := resolvePipelineWithInputCheck(source, DefaultLimits(), false)
	if err != nil {
		return nil, err
	}
	if document == nil || document.Schema() == nil {
		return nil, fmt.Errorf("tlps: unexpected type declaration state")
	}
	declaration := document.Schema().Declaration("__tlps_type")
	if declaration == nil || declaration.DeclaredType() == nil {
		return nil, fmt.Errorf("tlps: unexpected type declaration state")
	}
	return declaration.DeclaredType(), nil
}
