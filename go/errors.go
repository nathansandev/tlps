package tlps

import "errors"

// Sentinel errors for struct validation. These wrap the structural reason
// for a parse failure so callers (and tests) can identify the issue with
// errors.Is() without scraping the human-readable error message.
//
// The full error string still includes the source position and a snippet
// of the offending line via decodeError.
var (
	// ErrDuplicateStructDefinition: a struct with the same name was
	// declared more than once in the same file.
	ErrDuplicateStructDefinition = errors.New("duplicate struct definition")

	// ErrDuplicateField: a struct defines the same field twice.
	ErrDuplicateField = errors.New("duplicate field in struct definition")

	// ErrUnknownField: an instantiation references a field that is not
	// declared in the struct schema.
	ErrUnknownField = errors.New("field not defined in struct")

	// ErrUnknownStruct: an instantiation references a struct that has
	// not been defined (or is defined later in the file; the decoder is
	// single-pass).
	ErrUnknownStruct = errors.New("unknown struct type")

	// ErrStructConstConflict: a struct shares its name with a const
	// declared in the same file (in either order).
	ErrStructConstConflict = errors.New("name conflicts with struct/const")

	// ErrDuplicateKey indicates that an object literal repeats a key.
	ErrDuplicateKey         = errors.New("duplicate object key")
	ErrDuplicateDeclaration = errors.New("duplicate declaration")
	ErrDuplicateEnumMember  = errors.New("duplicate enum member")

	ErrUnknownType            = errors.New("unknown type")
	ErrTypeArity              = errors.New("invalid type argument arity")
	ErrTypeDepth              = errors.New("type expression depth exceeded")
	ErrTypeMismatch           = errors.New("type mismatch")
	ErrNumericRange           = errors.New("numeric range error")
	ErrEmptyInference         = errors.New("empty collection requires contextual type")
	ErrInvalidOptional        = errors.New("invalid optional type placement")
	ErrInvalidOptionalDefault = errors.New("optional field cannot have a default")
	ErrAmbiguousType          = errors.New("ambiguous type")
	ErrMissingRequiredField   = errors.New("missing required struct field")
	ErrUnguardedRecursion     = errors.New("unguarded recursive struct reference")
	ErrDuplicateBranch        = errors.New("duplicate union branch")
	ErrUnionNoMatch           = errors.New("union has no matching branch")
	ErrInvalidDiscriminator   = errors.New("invalid union discriminator")
	ErrUnknownDiscriminator   = errors.New("unknown union discriminator branch")
	ErrDiscriminatorMismatch  = errors.New("union discriminator does not match value")
)
