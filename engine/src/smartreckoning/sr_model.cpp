//-----------------------------------------------------------------------------
//
// SmartReckoning: MLP loader and inference. See sr_model.h.
//
//-----------------------------------------------------------------------------

#include "sr_model.h"

#include <cstdio>
#include <cstring>

namespace
{
	// Minimal whitespace tokenizer over the whole file.
	class Tokens
	{
		FILE *_f;
	public:
		explicit Tokens( FILE *f ) : _f( f ) { }
		bool Word( std::string &out )
		{
			char buf[256];
			if ( fscanf( _f, "%255s", buf ) != 1 )
				return false;
			out = buf;
			return true;
		}
		bool Expect( const char *word )
		{
			std::string w;
			return Word( w ) && ( w == word );
		}
		bool Int( int &v ) { return fscanf( _f, "%d", &v ) == 1; }
		bool Doubles( std::vector<double> &v, size_t n )
		{
			v.resize( n );
			for ( size_t i = 0; i < n; i++ )
				if ( fscanf( _f, "%lf", &v[i] ) != 1 )
					return false;
			return true;
		}
	};
}

bool SRMlp::Load( const char *path, std::string &err )
{
	_loaded = false;
	_names.clear( ); _mean.clear( ); _scale.clear( ); _layers.clear( ); _classes.clear( );

	FILE *f = fopen( path, "r" );
	if ( f == nullptr )
	{
		err = std::string( "cannot open " ) + path;
		return false;
	}

	Tokens t( f );
	int version = 0, nfeat = 0, nlayers = 0;
	bool ok = t.Expect( "SRMLP" ) && t.Int( version ) && ( version == 1 )
		&& t.Expect( "features" ) && t.Int( nfeat ) && ( nfeat > 0 );
	for ( int i = 0; ok && i < nfeat; i++ )
	{
		std::string name;
		ok = t.Word( name );
		_names.push_back( name );
	}
	ok = ok && t.Expect( "mean" ) && t.Doubles( _mean, nfeat )
		&& t.Expect( "scale" ) && t.Doubles( _scale, nfeat )
		&& t.Expect( "layers" ) && t.Int( nlayers ) && ( nlayers > 0 );

	int prevOut = nfeat;
	for ( int k = 0; ok && k < nlayers; k++ )
	{
		Layer L;
		std::string act;
		ok = t.Expect( "layer" ) && t.Int( L.in ) && t.Int( L.out ) && t.Word( act )
			&& ( L.in == prevOut ) && ( L.out > 0 )
			&& t.Doubles( L.W, static_cast<size_t>( L.in ) * L.out ) && t.Doubles( L.b, L.out );
		L.relu = ( act == "relu" );
		prevOut = L.out;
		_layers.push_back( L );
	}

	if ( ok && t.Expect( "classes" ))
	{
		for ( int i = 0; ok && i < prevOut; i++ )
		{
			int c;
			ok = t.Int( c );
			_classes.push_back( c );
		}
	}
	else
		ok = false;

	fclose( f );
	if ( ok == false )
	{
		err = std::string( "malformed model file " ) + path;
		return false;
	}
	for ( double &s : _scale )
		if ( s == 0 )
			s = 1;

	_loaded = true;
	return true;
}

int SRMlp::NumParameters( ) const
{
	int n = 0;
	for ( const Layer &L : _layers )
		n += static_cast<int>( L.W.size( ) + L.b.size( ));
	return n;
}

int SRMlp::Predict( const float *x ) const
{
	if ( _loaded == false )
		return -1;

	std::vector<double> a( _mean.size( )), next;
	for ( size_t i = 0; i < a.size( ); i++ )
		a[i] = ( static_cast<double>( x[i] ) - _mean[i] ) / _scale[i];

	for ( const Layer &L : _layers )
	{
		next.assign( L.out, 0.0 );
		for ( int j = 0; j < L.out; j++ )
			next[j] = L.b[j];
		for ( int i = 0; i < L.in; i++ )
		{
			const double ai = a[i];
			if ( ai == 0 )
				continue;
			const double *row = &L.W[static_cast<size_t>( i ) * L.out];
			for ( int j = 0; j < L.out; j++ )
				next[j] += ai * row[j];
		}
		if ( L.relu )
			for ( double &v : next )
				if ( v < 0 )
					v = 0;
		a.swap( next );
	}

	// argmax; ties go to the first (same as numpy / scikit-learn)
	size_t best = 0;
	for ( size_t j = 1; j < a.size( ); j++ )
		if ( a[j] > a[best] )
			best = j;
	return _classes[best];
}
