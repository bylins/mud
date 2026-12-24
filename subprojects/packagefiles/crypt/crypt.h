/**************************************************************************
* Function:    setkey
*
* Description: Set up the key schedule from the encryption key.
*
* Inputs:      char *key
*              pointer to 64 character array.  Each character represents a
*              bit in the key.
*
* Returns:     none
**************************************************************************/
void setkey(char *key);

/**************************************************************************
* Function:    encrypt
*
* Description: Uses DES to encrypt a 64 bit block of data.  Requires
*              setkey to be invoked with the encryption key before it may
*              be used.  The results of the encryption are stored in block.
*
* Inputs:      char *block
*              pointer to 64 character array.  Each character represents a
*              bit in the data block.
*
* Returns:     none
**************************************************************************/
void encrypt(char *block);

/**************************************************************************
* Function:    crypt
*
* Description: Clone of Unix crypt(3) function.
*
* Inputs:      char *pw
*              pointer to 8 character encryption key (user password)
*              char *salt
*              pointer to 2 character salt used to modify the DES results.
*
* Returns:     Pointer to static array containing the salt concatenated
*              on to the encrypted results.  Same as stored in passwd file.
**************************************************************************/
char *crypt(char *pw, char *salt);
